// Standalone motion test. Generated core: see ../build_variant.cjs.
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <Preferences.h>
#include "motion_math.h"
#include "test_logic.h"
bool continuousTest=false, pulseActive=false, lineLow=true;
int pulseSide=0;
unsigned long pulseStarted=0;
int sensorValue(int i);
void captureFault(const char* reason);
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
const unsigned long CONTROL_MS=20, ENCODER_STALL_MS=1800, TURN_TIMEOUT_MS=12000, LINE_LOST_CONFIRM_MS=2000;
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
bool finishAfterAlignment=false;
  bool postTurnRecovery=false;
  unsigned long postTurnRecoverySince=0, postTurnCenterSince=0;

WebServer server(80); Preferences preferences; Servo liftServo;
int sensorMin[6] = {4095,4095,4095,4095,4095,4095};
int sensorMax[6] = {0,0,0,0,0,0};
String autoTargetLine="B", trackingMode="center";
bool branchTaken=false, branchTurnCommitted=false, branchLineSeen=false, branchCenterCleared=false, lostLineHandled=false, missionFinished=true, returningJourney=false;
bool inventoryPaused=false, remoteStopped=false, isCalibrating=false, obstaclePaused=false, obstacleBeeped=false;
unsigned long lostLineTime=0, branchZoneStart=0, branchSearchStart=0, branchSettleUntil=0, calibStartTime=0, lastObstacleCheck=0;
const int SERVO_UP=0, SERVO_DOWN=60;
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
  captureFault(reason);motionFault=reason;remoteStopped=true;motorStop();
  // Never mark a failed turn/stall as a completed delivery.
}
void monitorWheel(float target,float measured,int pwm,unsigned long &stallSince,unsigned long &wrongSince){ 
  unsigned long now=millis();
  if(fabsf(target)>=18&&abs(pwm)>=55&&fabsf(measured)<3){
    if(!stallSince)stallSince=now;
    if(now-stallSince>=ENCODER_STALL_MS)failMotion(&stallSince==&leftStallSince?"Left wheel stalled or encoder missing":"Right wheel stalled or encoder missing");
  }else stallSince=0;
  if(fabsf(target)>=18&&target*measured<0&&fabsf(measured)>5){
    if(!wrongSince)wrongSince=now;
    if(now-wrongSince>=400)failMotion(&wrongSince==&leftWrongSince?"Left encoder direction mismatch":"Right encoder direction mismatch");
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
  leftPWM=pulseActive?(pulseSide!=2?200:0):lroundf(leftSpeedPID.step(targetLeftRPM,leftRPM,dt));
  rightPWM=pulseActive?(pulseSide!=1?200:0):lroundf(rightSpeedPID.step(targetRightRPM,rightRPM,dt));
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



bool onLine(int i){return sensorValue(i)>600;}
// The two middle eyes define reacquisition for every line-guided turn.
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





void followLine(){
  if(pulseActive)return;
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
      if(finishAfterAlignment){missionFinished=true;finishAfterAlignment=false;}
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
    if(continuousTest){failMotion("Continuous line test: line lost for 2000 ms");return;}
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

#include "standalone_control.h"
