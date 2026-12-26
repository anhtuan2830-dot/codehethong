#include <WiFi.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <Preferences.h>
#include "motion_math.h"

const char* WIFI_SSID = "XP";
const char* WIFI_PASSWORD = "123456789";
String piCallbackHost="172.20.10.3";
const uint16_t PI_CALLBACK_PORT=5000;
const bool USE_STATIC_IP = false;
IPAddress localIP(192,168,1,50), gateway(192,168,1,1), subnet(255,255,255,0);
const char* FALLBACK_AP_SSID = "Robot_ESP32";
const char* FALLBACK_AP_PASSWORD = "12345678";

#define ENA 12
#define IN1 14
#define IN2 27
#define ENB 26
#define IN3 4
#define IN4 25
#define BUZZER 23
#define ECHO 19
#define TRIG 5
#define SERVO 13
const int SENSOR_PINS[6] = {32,33,34,35,36,39};
// Labels on the 30-pin board: RX2=16, TX2=17, D18=18, D21=21.
const int ENC_LEFT_A=16, ENC_LEFT_B=17, ENC_RIGHT_A=18, ENC_RIGHT_B=21;
const int LEFT_ENCODER_SIGN=1, RIGHT_ENCODER_SIGN=1; // verify forward counts positive
const int LEFT_MOTOR_SIGN=1, RIGHT_MOTOR_SIGN=1;   // correct observed backward drive; keep motor wires unchanged
const unsigned long CONTROL_MS=20, ENCODER_STALL_MS=1800, TURN_TIMEOUT_MS=12000, LINE_LOST_CONFIRM_MS=3000;
portMUX_TYPE encoderMux=portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t leftCount=0, rightCount=0;
volatile uint8_t leftAB=0, rightAB=0;
uint32_t sampledLeft=0, sampledRight=0, turnStartLeft=0, turnStartRight=0;
uint32_t branchStartLeft=0, branchStartRight=0;
float leftRPM=0, rightRPM=0, targetLeftRPM=0, targetRightRPM=0, turnAngle=0;
int leftPWM=0, rightPWM=0, appliedLeftPWM=0, appliedRightPWM=0;
int appliedLeftDirection=0, appliedRightDirection=0;
Motion::WheelPID leftSpeedPID, rightSpeedPID;
Motion::LinePID linePID;
unsigned long lastControl=0, lastLineControl=0, leftStallSince=0, rightStallSince=0;
unsigned long leftWrongSince=0, rightWrongSince=0, stageStarted=0, turnLineSince=0, obstacleBuzzStarted=0;
unsigned long turnBrakeUntil=0;
bool turnOuterBrakeTriggered=false;
bool turnOuterEyeCleared=false;
unsigned long alignSettleSince=0;
unsigned long phasePausedSince=0;
unsigned long branchExitSince=0;
String motionFault="";
enum MotionStage { FOLLOW, LIFT_WAIT, LOWER_WAIT, TURN_180, TURN_SETTLE, ALIGN_FORWARD };
MotionStage motionStage=FOLLOW;

WebServer server(80); Preferences preferences; Servo liftServo;
int sensorMin[6] = {4095,4095,4095,4095,4095,4095};
int sensorMax[6] = {0,0,0,0,0,0};
String autoTargetLine="B", trackingMode="center", activeOrderId="";
bool branchTaken=false, branchTurnCommitted=false, branchLineSeen=false, branchCenterCleared=false, lostLineHandled=false, missionFinished=true, returningJourney=false;
bool inventoryPaused=false, remoteStopped=false, isCalibrating=false, obstaclePaused=false, obstacleBeeped=false, completionPending=false;
bool finishAfterAlignment=false;
  bool postTurnRecovery=false;
  unsigned long postTurnRecoverySince=0, postTurnCenterSince=0;
unsigned long lostLineTime=0, branchZoneStart=0, branchSearchStart=0, branchSettleUntil=0, calibStartTime=0, lastObstacleCheck=0, lastCallbackAttempt=0, lastWifiReconnect=0;
const int SERVO_UP=0, SERVO_DOWN=45;
const unsigned long CALLBACK_RETRY_MS=5000;
const unsigned long WIFI_RECONNECT_MS=10000;
const unsigned long TURN_SETTLE_STABLE_MS=100, ALIGN_FORWARD_MS=200, TURN_LINE_CONFIRM_MS=100, POST_TURN_RECOVERY_MS=2000;
const float TURN_MAX_REACQUIRE_DEGREES=225.0f;
const float ALIGN_FORWARD_RPM=35.0f, TURN_BRAKE_RPM=25.0f;
const unsigned long TURN_OUTER_BRAKE_MS=80;

void writeMotorPWM(int left,int right){
  left*=LEFT_MOTOR_SIGN;right*=RIGHT_MOTOR_SIGN;
  const int leftDirection=(left>0)-(left<0),rightDirection=(right>0)-(right<0);
  int wantedLeftPWM=constrain(abs(left),0,255),wantedRightPWM=constrain(abs(right),0,255);
  const bool turning180=motionStage==TURN_180;
  if(leftDirection!=appliedLeftDirection){analogWrite(ENA,0);appliedLeftPWM=0;digitalWrite(IN1,leftDirection<0?LOW:leftDirection>0?HIGH:LOW);digitalWrite(IN2,leftDirection<0?HIGH:LOW);appliedLeftDirection=leftDirection;}
  if(rightDirection!=appliedRightDirection){analogWrite(ENB,0);appliedRightPWM=0;digitalWrite(IN3,rightDirection<0?LOW:rightDirection>0?HIGH:LOW);digitalWrite(IN4,rightDirection<0?HIGH:LOW);appliedRightDirection=rightDirection;}
  if(turning180){
    appliedLeftPWM+=constrain(wantedLeftPWM-appliedLeftPWM,-12,12);
    appliedRightPWM+=constrain(wantedRightPWM-appliedRightPWM,-12,12);
  }else{appliedLeftPWM=wantedLeftPWM;appliedRightPWM=wantedRightPWM;}
  leftPWM=appliedLeftPWM;rightPWM=appliedRightPWM;
  analogWrite(ENA,appliedLeftPWM);analogWrite(ENB,appliedRightPWM);
}
void motorStop(){
  targetLeftRPM=targetRightRPM=0;leftPWM=rightPWM=appliedLeftPWM=appliedRightPWM=0;appliedLeftDirection=appliedRightDirection=0;
  leftSpeedPID.reset();rightSpeedPID.reset();
  leftStallSince=rightStallSince=leftWrongSince=rightWrongSince=0;
  digitalWrite(IN1,LOW);digitalWrite(IN2,LOW);digitalWrite(IN3,LOW);digitalWrite(IN4,LOW);analogWrite(ENA,0);analogWrite(ENB,0);
}
void motorDrive(float left,float right){
  targetLeftRPM=Motion::clamp(left,-Motion::MAX_RPM,Motion::MAX_RPM);
  targetRightRPM=Motion::clamp(right,-Motion::MAX_RPM,Motion::MAX_RPM);
}
void readEncoderCounts(uint32_t &left,uint32_t &right){
  portENTER_CRITICAL(&encoderMux);left=leftCount;right=rightCount;portEXIT_CRITICAL(&encoderMux);
}
void ARDUINO_ISR_ATTR leftEncoderISR(){
  portENTER_CRITICAL_ISR(&encoderMux);
  uint8_t next=(digitalRead(ENC_LEFT_A)<<1)|digitalRead(ENC_LEFT_B);
  // Inline arithmetic keeps the interrupt free of flash lookup tables.
  int8_t delta=leftAB==next||(leftAB^next)==3?0:(((leftAB>>1)^(next&1))?1:-1);
  leftCount+=LEFT_ENCODER_SIGN*delta;leftAB=next;
  portEXIT_CRITICAL_ISR(&encoderMux);
}
void ARDUINO_ISR_ATTR rightEncoderISR(){
  portENTER_CRITICAL_ISR(&encoderMux);
  uint8_t next=(digitalRead(ENC_RIGHT_A)<<1)|digitalRead(ENC_RIGHT_B);
  int8_t delta=rightAB==next||(rightAB^next)==3?0:(((rightAB>>1)^(next&1))?1:-1);
  rightCount+=RIGHT_ENCODER_SIGN*delta;rightAB=next;
  portEXIT_CRITICAL_ISR(&encoderMux);
}
void failMotion(const char* reason){
  if(motionFault.length()==0)Serial.printf("Motion fault: %s\n",reason);
  motionFault=reason;remoteStopped=true;motorStop();
  // Never mark a failed turn/stall as a completed delivery.
}
void monitorWheel(float target,float measured,int pwm,unsigned long &stallSince,unsigned long &wrongSince){
  unsigned long now=millis();
  if(fabsf(target)>=18&&abs(pwm)>=55&&fabsf(measured)<3){
    if(!stallSince)stallSince=now;
    if(now-stallSince>=ENCODER_STALL_MS)failMotion("Encoder missing or wheel stalled");
  }else stallSince=0;
  if(fabsf(target)>=18&&target*measured<0&&fabsf(measured)>5){
    if(!wrongSince)wrongSince=now;
    if(now-wrongSince>=400)failMotion("Encoder direction mismatch; verify SIGN and A/B wiring");
  }else wrongSince=0;
}
void updateWheelControl(){
  unsigned long now=millis(),elapsed=now-lastControl;
  if(elapsed<CONTROL_MS)return;
  lastControl=now;float dt=elapsed/1000.0f;uint32_t left,right;readEncoderCounts(left,right);
  int32_t dl=static_cast<int32_t>(left-sampledLeft),dr=static_cast<int32_t>(right-sampledRight);
  sampledLeft=left;sampledRight=right;
  leftRPM+=0.35f*(Motion::rpmFromCounts(dl,dt)-leftRPM);
  rightRPM+=0.35f*(Motion::rpmFromCounts(dr,dt)-rightRPM);
  if(obstaclePaused||missionFinished||isCalibrating||inventoryPaused||remoteStopped||motionFault.length()>0){motorStop();return;}
  if(elapsed>250){failMotion("Motion control deadline missed");return;}
  leftPWM=lroundf(leftSpeedPID.step(targetLeftRPM,leftRPM,dt));
  rightPWM=lroundf(rightSpeedPID.step(targetRightRPM,rightRPM,dt));
  monitorWheel(targetLeftRPM,leftRPM,leftPWM,leftStallSince,leftWrongSince);
  if(motionFault.length()>0)return;
  monitorWheel(targetRightRPM,rightRPM,rightPWM,rightStallSince,rightWrongSince);
  if(motionFault.length()>0)return;
  writeMotorPWM(leftPWM,rightPWM);
}
void servoUp(){ liftServo.write(SERVO_UP); } void servoDown(){ liftServo.write(SERVO_DOWN); }

long distanceCM(){ digitalWrite(TRIG,LOW);delayMicroseconds(2);digitalWrite(TRIG,HIGH);delayMicroseconds(10);digitalWrite(TRIG,LOW);long d=pulseIn(ECHO,HIGH,25000);return d?d*0.0343/2:999; }
void checkObstacle(){
  if(millis()-lastObstacleCheck<120)return; lastObstacleCheck=millis(); long d=distanceCM();
  if(!obstaclePaused && d<=10){motorStop();obstaclePaused=true;if(!obstacleBeeped){obstacleBeeped=true;obstacleBuzzStarted=millis();}}
  else if(obstaclePaused && d>13){obstaclePaused=false;obstacleBeeped=false;}
}
void obstacleBuzzerLoop(){
  if(isCalibrating)return;
  if(!obstacleBuzzStarted)return;
  unsigned long elapsed=millis()-obstacleBuzzStarted;
  if(elapsed>=720){digitalWrite(BUZZER,LOW);obstacleBuzzStarted=0;return;}
  digitalWrite(BUZZER,(elapsed/120)%2==0?HIGH:LOW);
}

void calibrationLoop(){
  if(!isCalibrating)return;
  if(millis()-calibStartTime<8000){for(int i=0;i<6;i++){int v=analogRead(SENSOR_PINS[i]);sensorMin[i]=min(sensorMin[i],v);sensorMax[i]=max(sensorMax[i],v);}digitalWrite(BUZZER,millis()%400<20?HIGH:LOW);return;}
  isCalibrating=false;digitalWrite(BUZZER,LOW);preferences.begin("line-calib",false);
  for(int i=0;i<6;i++){String a="min"+String(i),b="max"+String(i);preferences.putInt(a.c_str(),sensorMin[i]);preferences.putInt(b.c_str(),sensorMax[i]);}preferences.end();
  digitalWrite(BUZZER,HIGH);delay(600);digitalWrite(BUZZER,LOW);Serial.println("Calibration saved");
}
int sensorValue(int i){if(sensorMax[i]<=sensorMin[i])return 0;return constrain(map(analogRead(SENSOR_PINS[i]),sensorMin[i],sensorMax[i],1000,0),0,1000);}
bool onLine(int i){return sensorValue(i)>600;}
bool centerLineSeen(){return onLine(2)||onLine(3);}
bool selectedBranchCenterSeen(){return trackingMode=="left"?onLine(2):trackingMode=="right"?onLine(3):false;}
bool selectedBranchOuterSeen(){return trackingMode=="left"?(onLine(0)||onLine(1)):trackingMode=="right"?(onLine(4)||onLine(5)):false;}
bool selectedBranchPathSeen(){return trackingMode=="left"?(onLine(0)||onLine(1)||onLine(2)):trackingMode=="right"?(onLine(3)||onLine(4)||onLine(5)):false;}
float branchTurnAngle(){
  uint32_t left,right;readEncoderCounts(left,right);
  return Motion::turnDegrees(static_cast<int32_t>(left-branchStartLeft),static_cast<int32_t>(right-branchStartRight));
}
float branchApproachDistanceMm(){
  uint32_t left,right;readEncoderCounts(left,right);
  const int32_t dl=static_cast<int32_t>(left-branchStartLeft);
  const int32_t dr=static_cast<int32_t>(right-branchStartRight);
  return 0.5f*(Motion::absFloat(static_cast<float>(dl))+Motion::absFloat(static_cast<float>(dr)))*Motion::MM_PER_COUNT;
}
void beginTurn180(){
  motorStop();linePID.reset();readEncoderCounts(turnStartLeft,turnStartRight);
  motionStage=TURN_180;stageStarted=millis();turnLineSince=0;turnAngle=0;turnBrakeUntil=0;turnOuterBrakeTriggered=false;turnOuterEyeCleared=false;postTurnRecovery=false;postTurnRecoverySince=postTurnCenterSince=0;
}
void finishTurn180(){
  motorStop();linePID.reset();motionStage=TURN_SETTLE;stageStarted=millis();alignSettleSince=0;
  if(!returningJourney){returningJourney=true;postTurnRecovery=true;postTurnRecoverySince=postTurnCenterSince=0;}
  else{finishAfterAlignment=true;returningJourney=false;postTurnRecovery=false;postTurnRecoverySince=postTurnCenterSince=0;}
  trackingMode="center";branchTaken=false;branchTurnCommitted=false;branchLineSeen=false;branchCenterCleared=false;turnBrakeUntil=0;turnOuterBrakeTriggered=false;turnOuterEyeCleared=false;branchZoneStart=branchExitSince=branchSearchStart=branchSettleUntil=0;lostLineHandled=true;lostLineTime=0;
  lastLineControl=millis();
}
void updateTurn180(){
  uint32_t left,right;readEncoderCounts(left,right);
  int32_t dl=static_cast<int32_t>(left-turnStartLeft),dr=static_cast<int32_t>(right-turnStartRight);
  turnAngle=Motion::turnDegrees(dl,dr);
  const float minWheelTravel=Motion::PI_F*Motion::TRACK_WIDTH_MM*0.5f*(45.0f/180.0f);
  const bool bothMoved=(dl*Motion::MM_PER_COUNT>=minWheelTravel)&&(-dr*Motion::MM_PER_COUNT>=minWheelTravel);

  // Clockwise turn: clear the old line first, then use the rightmost eye as an early warning.
  const bool rightOuterEyeOnLine=onLine(5);
  if(!rightOuterEyeOnLine)turnOuterEyeCleared=true;
  if(turnOuterEyeCleared&&!turnOuterBrakeTriggered&&rightOuterEyeOnLine){
    turnOuterBrakeTriggered=true;turnBrakeUntil=millis()+TURN_OUTER_BRAKE_MS;
    Serial.println("Turn: right outer eye reacquired line; applying brief counter-torque");
  }
  if(turnBrakeUntil){
    if(static_cast<int32_t>(millis()-turnBrakeUntil)<0){motorDrive(-TURN_BRAKE_RPM,TURN_BRAKE_RPM);return;}
    turnBrakeUntil=0;
  }

  // The outer-eye hit permits earlier center-line confirmation; otherwise retain the encoder travel guard.
  if((bothMoved||turnOuterBrakeTriggered)&&centerLineSeen()){
    if(!turnLineSince)turnLineSince=millis();
    if(millis()-turnLineSince>=TURN_LINE_CONFIRM_MS){finishTurn180();return;}
  }else turnLineSince=0;
  if(fabsf(turnAngle)>=TURN_MAX_REACQUIRE_DEGREES||millis()-stageStarted>=TURN_TIMEOUT_MS){failMotion("Turn failed to reacquire line");return;}
  const float turnSpeed=turnOuterBrakeTriggered?Motion::TURN_RPM*0.55f:Motion::TURN_RPM;
  motorDrive(turnSpeed,-turnSpeed);
}int lineError(){
  const int weights[6]={-500,-200,-50,50,200,500};long sum=0, weighted=0;
  for(int i=0;i<6;i++){int v=sensorValue(i);if(v<=300)continue;if(trackingMode=="left"&&i>2)continue;if(trackingMode=="right"&&i<3)continue;sum+=v;weighted+=(long)v*weights[i];}
  return sum?weighted/sum:999;
}

void queueCompletionForPi(){
  completionPending=activeOrderId.length()>0;
  preferences.begin("completion",false);
  preferences.putBool("pending",completionPending);
  preferences.putString("order_id",activeOrderId);
  preferences.putString("warehouse",autoTargetLine);preferences.putString("pi_host",piCallbackHost);
  preferences.end();
  Serial.printf("Mission complete, waiting for Pi acknowledgement: %s\n",activeOrderId.c_str());
}

void reportCompletionToPi(){
  if(!completionPending||activeOrderId.length()==0||WiFi.status()!=WL_CONNECTED)return;
  if(lastCallbackAttempt!=0&&millis()-lastCallbackAttempt<CALLBACK_RETRY_MS)return;
  lastCallbackAttempt=millis();
  StaticJsonDocument<192> doc;
  doc["order_id"]=activeOrderId;
  doc["position"]=autoTargetLine;
  doc["event"]="mission_completed";
  String body;serializeJson(doc,body);
  WiFiClient client;HTTPClient http;
  String callbackUrl="http://";callbackUrl+=piCallbackHost;callbackUrl+=":";callbackUrl+=String(PI_CALLBACK_PORT);callbackUrl+="/delivery-complete";
  if(!http.begin(client,callbackUrl)){Serial.printf("Cannot start callback to Raspberry Pi at %s\n",callbackUrl.c_str());return;}
  http.setConnectTimeout(3000);http.setTimeout(10000);
  http.addHeader("Content-Type","application/json");
  int status=http.POST(body);http.end();
  if(status>=200&&status<300){
    Serial.printf("Pi acknowledged completed order %s\n",activeOrderId.c_str());
    completionPending=false;activeOrderId="";
    preferences.begin("completion",false);preferences.clear();preferences.end();
  }else Serial.printf("Completion callback failed HTTP %d; retrying\n",status);
}

void followLine(){
  if(obstaclePaused||missionFinished||isCalibrating||inventoryPaused||remoteStopped||motionFault.length()>0){
    if(!phasePausedSince)phasePausedSince=millis();
    motorStop();linePID.reset();lastLineControl=millis();turnLineSince=branchExitSince=0;return;
  }
  if(phasePausedSince){
    unsigned long pausedFor=millis()-phasePausedSince;
    stageStarted+=pausedFor;if(lostLineTime)lostLineTime+=pausedFor;if(branchSearchStart)branchSearchStart+=pausedFor;if(branchSettleUntil)branchSettleUntil+=pausedFor;if(turnBrakeUntil)turnBrakeUntil+=pausedFor;
    phasePausedSince=0;
  }
  if(motionStage==TURN_SETTLE){
    motorStop();
    if(millis()-stageStarted>=TURN_SETTLE_STABLE_MS){
      if(finishAfterAlignment){
        motionStage=FOLLOW;linePID.reset();lastLineControl=millis();
        missionFinished=true;finishAfterAlignment=false;postTurnRecovery=false;
        queueCompletionForPi();
      }else{
        motionStage=ALIGN_FORWARD;stageStarted=millis();motorDrive(ALIGN_FORWARD_RPM,ALIGN_FORWARD_RPM);
      }
    }
    return;
  }
  if(motionStage==ALIGN_FORWARD){
    if(millis()-stageStarted>=ALIGN_FORWARD_MS){
      motorStop();motionStage=FOLLOW;linePID.reset();lastLineControl=millis();
      if(postTurnRecovery)postTurnRecoverySince=millis();
      if(finishAfterAlignment){missionFinished=true;finishAfterAlignment=false;queueCompletionForPi();}
    }else motorDrive(ALIGN_FORWARD_RPM,ALIGN_FORWARD_RPM);
    return;
  }
  if(motionStage==LIFT_WAIT){motorStop();if(millis()-stageStarted>=2000){servoDown();motionStage=LOWER_WAIT;stageStarted=millis();}return;}
  if(motionStage==LOWER_WAIT){motorStop();if(millis()-stageStarted>=2000)beginTurn180();return;}
  if(motionStage==TURN_180){updateTurn180();return;}
  int active=0;for(int i=0;i<6;i++)if(onLine(i))active++;bool lost=active==0, junction=active>=4;
  if(lost){if(!lostLineTime)lostLineTime=millis();}else{lostLineTime=0;lostLineHandled=false;}
  if(lost&&!branchSearchStart&&!lostLineHandled&&millis()-lostLineTime>=LINE_LOST_CONFIRM_MS){
    motorStop();linePID.reset();lostLineHandled=true;
    if(!returningJourney){servoUp();motionStage=LIFT_WAIT;stageStarted=millis();}else beginTurn180();
    return;
  }
  // After the outbound 180-degree turn, keep searching slowly until the center
  // sensors hold the return line; at other destinations, hold position on line loss.
  if(postTurnRecovery){
    if(centerLineSeen()){
      if(!postTurnCenterSince)postTurnCenterSince=millis();
      if(millis()-postTurnCenterSince>=TURN_LINE_CONFIRM_MS){
        postTurnRecovery=false;postTurnRecoverySince=postTurnCenterSince=0;
      }
    }else postTurnCenterSince=0;
    if(postTurnRecovery&&postTurnRecoverySince&&millis()-postTurnRecoverySince>=POST_TURN_RECOVERY_MS){
      failMotion("Center line not stable after 180-degree turn");return;
    }
  }
  if(lost&&!branchSearchStart&&!postTurnRecovery){motorStop();linePID.reset();return;}
  if(!branchTaken&&trackingMode=="center"&&(autoTargetLine=="A"||autoTargetLine=="C")){
    if(junction){
      if(!branchZoneStart)branchZoneStart=millis();
      // Stop at the junction while confirming it; do not roll through it during debounce.
      motorStop();linePID.reset();
      if(millis()-branchZoneStart<40)return;
      bool out=!returningJourney;
      trackingMode=autoTargetLine=="A"?(out?"left":"right"):(out?"right":"left");
      branchTaken=true;branchTurnCommitted=false;branchLineSeen=false;
      branchSearchStart=millis();branchSettleUntil=millis()+100;
      readEncoderCounts(branchStartLeft,branchStartRight);
      branchZoneStart=0;branchExitSince=0;linePID.reset();
    }else branchZoneStart=0;
  }
  // Route turns: drive 100 mm beyond the junction using both encoders,
  // then pivot around the stationary inner wheel until the center eyes reacquire line.
  if(branchTaken&&trackingMode!="center"){
    if(branchSettleUntil){
      motorStop();
      if(static_cast<int32_t>(millis()-branchSettleUntil)<0)return;
      readEncoderCounts(branchStartLeft,branchStartRight);
      branchSettleUntil=0;branchTurnCommitted=false;branchCenterCleared=false;
      linePID.reset();
    }
    if(!branchTurnCommitted){
      if(branchApproachDistanceMm()<100.0f){motorDrive(Motion::BASE_RPM,Motion::BASE_RPM);return;}
      motorStop();readEncoderCounts(branchStartLeft,branchStartRight);
      branchTurnCommitted=true;branchCenterCleared=false;branchLineSeen=false;branchExitSince=0;
      return;
    }
    const float angle=branchTurnAngle();
    const float absAngle=fabsf(angle);
    if(absAngle>=10.0f&&!selectedBranchPathSeen())branchCenterCleared=true;
    if(absAngle>=20.0f&&branchCenterCleared&&selectedBranchPathSeen()){
      if(!branchExitSince)branchExitSince=millis();
      branchLineSeen=true;motorStop();
      if(millis()-branchExitSince>=80){trackingMode="center";branchTurnCommitted=false;branchLineSeen=false;branchCenterCleared=false;linePID.reset();branchExitSince=0;branchSearchStart=0;}
      else return;
    }else branchExitSince=0;
    if(absAngle>=100.0f){failMotion("Branch line not reacquired before 100-degree safety limit");return;}
    if(branchSearchStart&&millis()-branchSearchStart>=8000){failMotion("Selected branch line not reacquired");return;}
  }
  unsigned long now=millis(),elapsed=now-lastLineControl;if(elapsed<CONTROL_MS)return;
  lastLineControl=now;float dt=elapsed/1000.0f;
  int e=lineError();if(e==999){linePID.reset();if(branchTaken&&trackingMode=="left")motorDrive(-Motion::TURN_RPM,Motion::TURN_RPM);else if(branchTaken&&trackingMode=="right")motorDrive(Motion::TURN_RPM,-Motion::TURN_RPM);else if(trackingMode=="left")motorDrive(0,25);else if(trackingMode=="right")motorDrive(25,0);else motorDrive(20,20);return;}
  float error=e/250.0f;
  if(branchTaken&&trackingMode!="center"){
    if(branchSettleUntil){
      motorStop();
      if(static_cast<int32_t>(millis()-branchSettleUntil)<0)return;
      // Start encoder yaw measurement after the 100 ms mechanical settle.
      readEncoderCounts(branchStartLeft,branchStartRight);
      branchSettleUntil=0;
      linePID.reset();
    }
    // Pivot in place: inner wheel reverses while the outer wheel advances at equal RPM.
    if(trackingMode=="left")motorDrive(-Motion::TURN_RPM,Motion::TURN_RPM);
    else motorDrive(Motion::TURN_RPM,-Motion::TURN_RPM);
    return;
  }
  float correction=linePID.step(error,dt);
  float base=Motion::BASE_RPM*(1.0f-0.45f*fabsf(error));
  motorDrive(Motion::clamp(base+correction,0,Motion::MAX_RPM),Motion::clamp(base-correction,0,Motion::MAX_RPM));
}
bool startMission(String target,String orderId){
  if(!missionFinished||isCalibrating||completionPending||motionFault.length()>0||orderId.length()==0||(target!="A"&&target!="B"&&target!="C"))return false;
  motorStop();linePID.reset();motionStage=FOLLOW;phasePausedSince=branchExitSince=0;lastLineControl=millis();finishAfterAlignment=false;postTurnRecovery=false;postTurnRecoverySince=postTurnCenterSince=0;alignSettleSince=0;
  autoTargetLine=target;activeOrderId=orderId;trackingMode="center";branchTaken=false;branchTurnCommitted=false;branchLineSeen=false;branchCenterCleared=false;lostLineHandled=false;lostLineTime=0;branchZoneStart=branchSearchStart=branchSettleUntil=0;returningJourney=false;missionFinished=false;inventoryPaused=false;remoteStopped=false;Serial.printf("Mission %s: %s\n",activeOrderId.c_str(),target.c_str());return true;
}
void reply(int status,bool ok,String message){
  StaticJsonDocument<1536> doc;doc["ok"]=ok;doc["message"]=message;doc["target"]=autoTargetLine;doc["order_id"]=activeOrderId;doc["busy"]=!missionFinished;doc["completion_pending"]=completionPending;doc["inventory_paused"]=inventoryPaused;doc["ip"]=WiFi.localIP().toString();
  uint32_t left,right;readEncoderCounts(left,right);
  doc["encoder_left"]=static_cast<int32_t>(left);doc["encoder_right"]=static_cast<int32_t>(right);
  doc["rpm_left"]=leftRPM;doc["rpm_right"]=rightRPM;doc["target_rpm_left"]=targetLeftRPM;doc["target_rpm_right"]=targetRightRPM;
  doc["turn_degrees"]=turnAngle;doc["turn_outer_brake_triggered"]=turnOuterBrakeTriggered;doc["turn_brake_active"]=turnBrakeUntil!=0;doc["motion_fault"]=motionFault;doc["calibrating"]=isCalibrating;
  doc["firmware"]="encoder-pwm200-v2";doc["pi_callback_host"]=piCallbackHost;
  doc["pwm_left"]=leftPWM;doc["pwm_right"]=rightPWM;
  doc["pwm_base"]=Motion::BASE_PWM;doc["pwm_max"]=Motion::MAX_PWM;
  doc["remote_stopped"]=remoteStopped;doc["obstacle_paused"]=obstaclePaused;
  doc["tracking_mode"]=trackingMode;doc["branch_taken"]=branchTaken;doc["branch_turn_committed"]=branchTurnCommitted;doc["branch_line_seen"]=branchLineSeen;doc["branch_turn_degrees"]=branchTaken?branchTurnAngle():0;
  int activeSensors=0;for(int i=0;i<6;i++)if(onLine(i))activeSensors++;doc["active_sensors"]=activeSensors;
  doc["motion_stage"]=motionStage==FOLLOW?"follow":motionStage==LIFT_WAIT?"lift_wait":motionStage==LOWER_WAIT?"lower_wait":motionStage==TURN_180?"turn_180":motionStage==TURN_SETTLE?"turn_settle":"align_forward";
  String out;serializeJson(doc,out);server.send(status,"application/json",out);
}
void handleQr(){
  StaticJsonDocument<256> body;if(deserializeJson(body,server.arg("plain"))){reply(400,false,"Invalid JSON");return;}String mode=body["mode"]|"",pos=body["position"]|"",orderId=body["order_id"]|"";
  if(mode=="auto"){
    if(pos=="cancel"){
      if(orderId.length()>0&&activeOrderId.length()>0&&orderId!=activeOrderId){reply(409,false,"Cancellation order id does not match active mission");return;}
      motorStop();missionFinished=true;motionStage=FOLLOW;activeOrderId="";completionPending=false;
      returningJourney=false;finishAfterAlignment=false;remoteStopped=false;motionFault="";isCalibrating=false;
      trackingMode="center";branchTaken=false;branchTurnCommitted=false;branchLineSeen=false;branchCenterCleared=false;
      branchZoneStart=branchExitSince=branchSearchStart=branchSettleUntil=lostLineTime=0;lostLineHandled=false;phasePausedSince=0;
      preferences.begin("completion",false);preferences.clear();preferences.end();
      lastLineControl=millis();reply(200,true,"Mission cancelled; motors stopped and ESP32 ready");return;
    }
    if(pos=="pause"){inventoryPaused=true;motorStop();reply(200,true,"Paused by inventory");return;}
    // A stock-resume must never clear an explicit emergency stop. Return a
    // failure so the Pi keeps its paused warning instead of claiming motion.
    if(pos=="resume"){inventoryPaused=false;if(remoteStopped){reply(409,false,"Emergency stop is active");return;}reply(200,true,"Inventory pause released");return;}
    if(startMission(pos,orderId)){IPAddress caller=server.client().remoteIP();if(caller!=IPAddress(0,0,0,0))piCallbackHost=caller.toString();preferences.begin("completion",false);preferences.putString("pi_host",piCallbackHost);preferences.end();reply(200,true,"Mission started");return;}reply(409,false,"Robot busy, calibrating, waiting for acknowledgement, or order_id is missing");return;
  }
  if(mode=="manual"){
    if(pos=="stop"){remoteStopped=true;motorStop();reply(200,true,"Stopped");return;}
    if(pos=="up"){servoUp();reply(200,true,"Servo up");return;}
    if(pos=="down"){servoDown();reply(200,true,"Servo down");return;}
  }
  reply(400,false,"Unsupported command");
}
void handleCompletionAck(){
  StaticJsonDocument<192> body;
  if(deserializeJson(body,server.arg("plain"))){reply(400,false,"Invalid completion acknowledgement JSON");return;}
  String orderId=body["order_id"]|"";
  if(orderId.length()==0){reply(400,false,"order_id is required");return;}
  if(!completionPending&&activeOrderId.length()==0){reply(200,true,"Completion was already acknowledged");return;}
  if(!completionPending||orderId!=activeOrderId){reply(409,false,"Completion order id does not match ESP32 state");return;}
  completionPending=false;activeOrderId="";
  preferences.begin("completion",false);preferences.clear();preferences.end();
  reply(200,true,"Completion acknowledged by Raspberry Pi");
}
void handleHealth(){reply(200,true,"ESP32 6-eye robot ready");}
void handleCalibrate(){if(!missionFinished){reply(409,false,"Robot busy");return;}isCalibrating=true;calibStartTime=millis();for(int i=0;i<6;i++){sensorMin[i]=4095;sensorMax[i]=0;}reply(200,true,"Calibrating for 8 seconds");}
void handleSetLine(){reply(410,false,"Use POST /qr from Raspberry Pi with order_id");}
void connectWifi(){
  WiFi.mode(WIFI_STA);if(USE_STATIC_IP)WiFi.config(localIP,gateway,subnet);WiFi.begin(WIFI_SSID,WIFI_PASSWORD);Serial.printf("Connecting to %s",WIFI_SSID);
  for(int i=0;i<40&&WiFi.status()!=WL_CONNECTED;i++){delay(500);Serial.print('.');}
  if(WiFi.status()==WL_CONNECTED){Serial.printf("\nESP32 IP: %s\n",WiFi.localIP().toString().c_str());return;}
  WiFi.mode(WIFI_AP);WiFi.softAP(FALLBACK_AP_SSID,FALLBACK_AP_PASSWORD);Serial.printf("\nWi-Fi failed; fallback AP: %s\n",WiFi.softAPIP().toString().c_str());
}
void maintainWifi(){
  if(WiFi.status()==WL_CONNECTED||millis()-lastWifiReconnect<WIFI_RECONNECT_MS)return;
  lastWifiReconnect=millis();
  WiFi.reconnect();
  Serial.println("Retrying Wi-Fi connection");
}
void setup(){
  Serial.begin(115200);pinMode(ENA,OUTPUT);pinMode(ENB,OUTPUT);pinMode(IN1,OUTPUT);pinMode(IN2,OUTPUT);pinMode(IN3,OUTPUT);pinMode(IN4,OUTPUT);for(int i=0;i<6;i++)pinMode(SENSOR_PINS[i],INPUT);pinMode(TRIG,OUTPUT);pinMode(ECHO,INPUT);pinMode(BUZZER,OUTPUT);digitalWrite(BUZZER,LOW);liftServo.attach(SERVO);servoDown();motorStop();
  pinMode(ENC_LEFT_A,INPUT_PULLUP);pinMode(ENC_LEFT_B,INPUT_PULLUP);pinMode(ENC_RIGHT_A,INPUT_PULLUP);pinMode(ENC_RIGHT_B,INPUT_PULLUP);
  leftAB=(digitalRead(ENC_LEFT_A)<<1)|digitalRead(ENC_LEFT_B);rightAB=(digitalRead(ENC_RIGHT_A)<<1)|digitalRead(ENC_RIGHT_B);
  attachInterrupt(digitalPinToInterrupt(ENC_LEFT_A),leftEncoderISR,CHANGE);attachInterrupt(digitalPinToInterrupt(ENC_LEFT_B),leftEncoderISR,CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_RIGHT_A),rightEncoderISR,CHANGE);attachInterrupt(digitalPinToInterrupt(ENC_RIGHT_B),rightEncoderISR,CHANGE);
  readEncoderCounts(sampledLeft,sampledRight);lastControl=lastLineControl=millis();
  preferences.begin("line-calib",true);for(int i=0;i<6;i++){String a="min"+String(i),b="max"+String(i);sensorMin[i]=preferences.getInt(a.c_str(),0);sensorMax[i]=preferences.getInt(b.c_str(),4095);}preferences.end();
  preferences.begin("completion",true);piCallbackHost=preferences.getString("pi_host","172.20.10.3");completionPending=preferences.getBool("pending",false);if(completionPending){activeOrderId=preferences.getString("order_id","");autoTargetLine=preferences.getString("warehouse","B");if(activeOrderId.length()==0)completionPending=false;}preferences.end();
  connectWifi();server.on("/health",HTTP_GET,handleHealth);server.on("/completion-ack",HTTP_POST,handleCompletionAck);server.on("/qr",HTTP_POST,handleQr);server.on("/calibrate",HTTP_POST,handleCalibrate);server.on("/setLine",HTTP_GET,handleSetLine);server.begin();
}
void loop(){server.handleClient();maintainWifi();calibrationLoop();checkObstacle();obstacleBuzzerLoop();followLine();updateWheelControl();reportCompletionToPi();delay(2);}
