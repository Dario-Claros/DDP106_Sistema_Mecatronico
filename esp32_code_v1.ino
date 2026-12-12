#include <Stepper.h>
#include <ESP32Servo.h>
#include <time.h>
#include <WiFi.h>
#include <sntp.h>
#include <Firebase_ESP_Client.h>
#include "addons/TokenHelper.h"
#include "addons/RTDBHelper.h"

#define API_KEY "AIzaSyDmLD2-nflUfOczydE4ckOpy-QkG9HD4Uk"
#define DATA_BASE_URL "https://pastillero-18645-default-rtdb.firebaseio.com/"

FirebaseData fdbo;
FirebaseData stream;
FirebaseAuth auth;
FirebaseConfig config;
bool signUpOK=false;

//Conexion a internet
const char* ssid = "CLARO1_F4DA59";
const char* password = "T1708mPoxS";

//Hora servidor
const char* ntpServer1 = "pool.ntp.org";
const char* ntpServer2 = "time.nist.gov";

// Configuracion El Salvador
const long gmtOffset_sec = -21600;
const int daylightOffset_sec = 0;

struct tm tiempoActual;

// 28BYJ-48 + ULN2003 (Stepper aspas)
const int IN1 = 13;
const int IN2 = 12;
const int IN3 = 14;
const int IN4 = 27;
const int pasosPorRevolucion = 2048;
Stepper motor(pasosPorRevolucion, IN1, IN3, IN2, IN4);


//SERVO
Servo servo;
const int servoPin = 26;

//Botones
const int btnVerde = 33;
const int btnRojo = 25;

//infrarrojo
const int sensorIR = 32;

//DOSIS
struct dosis {

  //--------Configuracion de usuario---------
  String nombre; 

  //Hora programada
  int hora; 
  int minuto;

  int contenedor; //numero de contenedor en el que esta la pastilla, igual queda en el array(i+1) pero me gusta mas asi

  //condicion para toma
  bool hay_condi; //para verificar si hay o no condicion, si no hay la pastilla solo se dispensa a la hora
  String msg_condi; //mensaje de condicion para antes de tomar la pastilla, ej. ¿Ya desayunaste?
  bool dispensar_igual; //si es true, la pastilla se dispensa aunque la condicion no se cumpla como ultimo recurso
  int intentos; //numero de intentos de confirmacion de condi

  //----------estado de la dosis--------------------
  bool dispensadoHoy;
  bool agarrado; //sensor infrarrojo detecta que la pastilla fue agarrada


  //--------------Variables de control------------------
  unsigned long proximaPregunta; //cuanto para saber cuando hacerla
  int intentosRealizados=0; //usuario respondio NO 
  bool esperandoRespuesta=false; //Estoy revisando si ha respondido los botones
  bool procesoActivo=false; 
  //Control del sensor IR después de dispensar
  bool esperandoRetiro = false;
  unsigned long limiteRetiro = 0;

};

//configuracion general 
  int wait_msg=1; //cuanto tiempo en minutos se va a esperar para volver a preguntar si la persona responde no
  int tiempoRespuesta=5; // minutos que tiene el usuario para responder

  bool resetDiarioHecho = false; //reseteo de las variables de control
  bool pruebaHecha = false;

dosis medic[7]; 

void setup() {

  Serial.begin(115200);

  //pedirHoraPrueba();

   // Conectarse al WiFi
  WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
    Serial.println();
  Serial.println("WiFi conectado!");

  //Obtener hora
    configTime(
    gmtOffset_sec,
    daylightOffset_sec,
    ntpServer1,
    ntpServer2
  );

  // Stepper
  motor.setSpeed(5);

  // Servo
  servo.attach(servoPin);
  servo.write(0);

  //Botones
  pinMode(btnVerde, INPUT_PULLUP);
  pinMode(btnRojo, INPUT_PULLUP);

  //IR
  pinMode(sensorIR, INPUT);

  config.api_key = API_KEY;
  config.database_url = DATA_BASE_URL;

  if(Firebase.signUp(&config, &auth, "", "")){
     Serial.println("Conexión a firebase, signUp OK");
     signUpOK = true;
  }else{
    Serial.printf("%s\n", config.signer.signupError.message.c_str());
  }

  config.token_status_callback = tokenStatusCallback;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  if(!Firebase.RTDB.beginStream(&stream, "/pastillero")){
  Serial.println("No se pudo iniciar stream");
  Serial.println(stream.errorReason());
  }

  Firebase.RTDB.setStreamCallback(
    &stream,
    streamCallback,
    streamTimeoutCallback
  );

  

}

void loop(){

  if(getLocalTime(&tiempoActual)){

    int horaActual = tiempoActual.tm_hour;
    int minutoActual = tiempoActual.tm_min;

    resetVar(horaActual, minutoActual);

    for(int i = 0; i < 7; i++){

      verAgarrado(i);
      
      if(medic[i].hora == horaActual &&
         medic[i].minuto == minutoActual &&
         medic[i].dispensadoHoy == false &&
         medic[i].procesoActivo == false){
          iniciarDosis(i);
        }
      if(medic[i].procesoActivo == true &&
         medic[i].esperandoRespuesta == false &&
         millis() >= medic[i].proximaPregunta){
          medic[i].esperandoRespuesta=true;
          pruebaHecha = false;
          iniciarDosis(i); //???????????!!!!!!!!!! VER SI NECESITA OTRA FUNCION
         }
         
    }


  }
}

//FUNCIONES
//TODO LO QUE SEA SOBRE EL SERIAL SE VA A BORRAR DESPUES DE TENER LA APP

void dispensar(int i){
  //si se usa metodo de posicion global (tentativo) (homesensor??)
  //int pasos = round((float)celda*pasosPorRevolucion/7) - poscGlobal
  //poscGlobal += pasos
  int pasos = round((float)medic[i].contenedor*pasosPorRevolucion/7);
  girarMotor(pasos);
  abrirCompuerta();
  girarMotor(-pasos);

  medic[i].dispensadoHoy=true;
  medic[i].procesoActivo=false;
  medic[i].esperandoRespuesta=false;

  //ENVIAR MENSAJE A FIREBASE
 
 
   // Empieza a esperar que retiren la pastilla
  Serial.println("Estoy esperando que IR detecte");
  medic[i].agarrado = false;
  medic[i].esperandoRetiro = true;
  medic[i].limiteRetiro = millis() + (5 * 60000UL); // se han puesto 5 minutos de tiempo antes de asumir que no
}

//Gira el stepper para las aspas
void girarMotor(int pasos){
  motor.step(pasos);
  delay(2000);
}

//Abre compuerta de dispensación
void abrirCompuerta(){
  servo.write(180);
  delay(2000);
  servo.write(0);
  delay(500);
}

void iniciarDosis(int i){

  Serial.print("Dosis: ");
  Serial.println(medic[i].nombre);

  if(medic[i].hay_condi == false){
    Serial.println("Esta dosis no tiene condicion. Dispensando...");

    dispensar(i);

    //NOTIFICACION A FIREBASE

    return;
  }

  medic[i].procesoActivo = true;
  medic[i].esperandoRespuesta = true;

  Serial.println("Esta dosis tiene una condicion.");
  Serial.print("Pregunta: ");
  Serial.println(medic[i].msg_condi);
  revisarBtns(i);


}

void revisarBtns(int i){
 // unsigned long inicio = millis();
  Serial.println("Llegue a revisarbtns");
  while(medic[i].esperandoRespuesta == true) { //&& millis() - inicio < tiempoRespuesta * 60000UL
    if(pruebaHecha==false){
      Serial.println("Entre al while");
      pruebaHecha=true;
    }
    
    
    if(digitalRead(btnVerde)==LOW){
      Serial.println("entre al verde");
      dispensar(i);
      delay(300);
      medic[i].esperandoRespuesta = false;
      
      return;
      
    }

    if(digitalRead(btnRojo)==LOW){
      Serial.println("entre al rojo");
      resp_negativa(i);
      
      return;
      
    }
    
  }
  resp_negativa(i);
}

void resp_negativa(int i){
      medic[i].intentosRealizados++;
      if(medic[i].intentosRealizados >= medic[i].intentos){
        if(medic[i].dispensar_igual == true){
          dispensar(i);
          
        }

        medic[i].procesoActivo = false;
        medic[i].esperandoRespuesta = false;

        //NOTIFICACION FIREBASE
        Serial.println("Ya no voy a dispensar");
        return;
      }

      Serial.print("Intento ");
      Serial.print(medic[i].intentosRealizados);
      Serial.print(" de ");
      Serial.println(medic[i].intentos);

      //Espera
      medic[i].proximaPregunta = millis() + (wait_msg * 60000UL);
      medic[i].esperandoRespuesta = false;

        //SOLO PARA PRUEBA - mostrar cuenta regresiva
  while(millis() < medic[i].proximaPregunta){

    unsigned long restante =
      medic[i].proximaPregunta - millis();

    Serial.print("Faltan ");
    Serial.print(restante / 1000);
    Serial.println(" segundos");

    delay(1000);
  }

      delay(300);
      return;
}

void resetVar(int horaActual, int minutoActual){

    if (horaActual == 0 && minutoActual == 0 && !resetDiarioHecho) {

      for (int i = 0; i < 7; i++) {

        medic[i].dispensadoHoy = false;
        medic[i].agarrado = false;

        medic[i].proximaPregunta = 0;
        medic[i].intentosRealizados = 0;
        medic[i].esperandoRespuesta = false;
        medic[i].procesoActivo = false;

        medic[i].esperandoRetiro = false;
        medic[i].limiteRetiro = 0;
      }

      resetDiarioHecho = true;
    }

    // Cuando ya pasó la medianoche,
    // dejamos lista la bandera para el próximo día
    if (horaActual != 0 || minutoActual != 0) {
      resetDiarioHecho = false;
    }
}

void verAgarrado(int i){
  
  // Si esta dosis no está esperando retiro, no hacemos nada
  if(medic[i].esperandoRetiro == false){
    return;
  }

  // La pastilla fue retirada
  if(digitalRead(sensorIR) == LOW){

    medic[i].agarrado = true;
    medic[i].esperandoRetiro = false;

    Serial.print("La pastilla fue retirada: ");
    Serial.println(medic[i].nombre);

    // NOTIFICACION / ACTUALIZAR FIREBASE:
    // "La pastilla fue retirada"

    return;
  }

  // Pasaron los 5 minutos y nunca se detectó el retiro
  if(millis() >= medic[i].limiteRetiro){

    medic[i].agarrado = false;
    medic[i].esperandoRetiro = false;

    Serial.print("NO se retiro la pastilla: ");
    Serial.println(medic[i].nombre);

    // ==========================================
    // NOTIFICACION FIREBASE:
    // "La pastilla no fue retirada"
    // ==========================================

    return;
  }

}

void pedirHoraPrueba() {

  Serial.println("Ingrese la hora para medic[0] (0-23):");

  while (Serial.available() == 0) {
    // Esperar a que el usuario escriba
  }

  medic[0].hora = Serial.parseInt();

  // Limpiar lo que quede en el buffer
  while (Serial.available() > 0) {
    Serial.read();
  }


  Serial.println("Ingrese los minutos para medic[0] (0-59):");

  while (Serial.available() == 0) {
    // Esperar a que el usuario escriba
  }

  medic[0].minuto = Serial.parseInt();

  while (Serial.available() > 0) {
    Serial.read();
  }


  Serial.println("Hora configurada para medic[0]:");

  Serial.print(medic[0].hora);
  Serial.print(":");

  if (medic[0].minuto < 10) {
    Serial.print("0");
  }

  Serial.println(medic[0].minuto);
}

void cargarTodosMedicamentos(){
  for(int i=0; i<7; i++){
    cargarmedicamento(i);
  }
}

void cargarmedicamento(int i){

    int num = i+1;
    String ruta = "/pastillero/compartimento_" + String(num);

  if(Firebase.RTDB.getJSON(&fdbo, ruta)){

    FirebaseJson &json = fdbo.jsonObject();

    FirebaseJsonData dato;

    // NOMBRE
    json.get(dato, "medicamento");
    if(dato.success){
      medic[i].nombre = dato.stringValue;
    }

    // HORA
    json.get(dato, "hora");
    if(dato.success){
      medic[i].hora = dato.intValue;
    }

    // MINUTO
    json.get(dato, "minutos");
    if(dato.success){
      medic[i].minuto = dato.intValue;
    }

    // CONTENEDOR
    json.get(dato, "compartimiento_id");
    if(dato.success){
      medic[i].contenedor = dato.intValue;
    }

    // HAY CONDICION
    json.get(dato, "hay_condicion");
    if(dato.success){
      medic[i].hay_condi = dato.boolValue;
    }

    // MENSAJE CONDICION
    json.get(dato, "msg_condicion");
    if(dato.success){
      medic[i].msg_condi = dato.stringValue;
    }

    // DISPENSAR IGUAL
    json.get(dato, "liberar_por_emergencia");
    if(dato.success){
      medic[i].dispensar_igual = dato.boolValue;
    }

    // INTENTOS
    json.get(dato, "intentos");
    if(dato.success){
      medic[i].intentos = dato.intValue;
    }


    Serial.print("Medicamento ");
    Serial.print(i);
    Serial.println(" cargado correctamente");

  }else{

    Serial.print("Error leyendo medicamento ");
    Serial.println(i);

    Serial.println(fdbo.errorReason());
  }
}

void streamCallback(FirebaseStream data){

  Serial.println("Hubo un cambio en Firebase");

  Serial.print("Ruta: ");
  Serial.println(data.dataPath());

  Serial.print("Tipo: ");
  Serial.println(data.dataType());

  // cada vez que cambie algo,
  // vuelves a cargar configuración
  cargarTodosMedicamentos();
}

void streamTimeoutCallback(bool timeout){

  if(timeout){
    Serial.println("Stream timeout");
  }
}




