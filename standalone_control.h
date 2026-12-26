#pragma once
#include "test_ui.h"

const char* TEST_SSID="HUET_TEST";
const char* TEST_PASSWORD="12345678";
const char* CALIB_NAMESPACE="test-line-calib";
unsigned long doneBeepUntil=0,runStarted=0;
uint32_t runStartLeft=0,runStartRight=0;
struct FaultSnapshot {
  bool valid=false;
  String reason;
  unsigned long elapsed=0;
  int32_t countsLeft=0,countsRight=0;
  float rpmLeft=0,rpmRight=0,targetLeft=0,targetRight=0,angle=0;
  int pwmLeft=0,pwmRight=0;
} lastFault;
struct PulseSnapshot {
  bool valid=false;
  int side=0;
  unsigned long elapsed=0;
  int32_t countsLeft=0,countsRight=0;
} lastPulse;

bool calibrationValid(){
  for(int i=0;i<6;i++)if(!TestLogic::calibrated(sensorMin[i],sensorMax[i]))return false;
  return true;
}
int sensorValue(int i){return TestLogic::normalize(analogRead(SENSOR_PINS[i]),sensorMin[i],sensorMax[i],lineLow);}
void captureFault(const char* reason){
  // Preserve the first failure, before failMotion zeros targets/PWM.
  if(motionFault.length()>0)return;
  uint32_t left,right;readEncoderCounts(left,right);
  lastFault.valid=true;lastFault.reason=reason;lastFault.elapsed=millis()-runStarted;
  lastFault.countsLeft=static_cast<int32_t>(left-runStartLeft);
  lastFault.countsRight=static_cast<int32_t>(right-runStartRight);
  lastFault.rpmLeft=leftRPM;lastFault.rpmRight=rightRPM;
  lastFault.targetLeft=targetLeftRPM;lastFault.targetRight=targetRightRPM;
  lastFault.pwmLeft=leftPWM;lastFault.pwmRight=rightPWM;lastFault.angle=turnAngle;
  Serial.printf("FAULT %s | target %.1f/%.1f rpm %.1f/%.1f PWM %d/%d counts %ld/%ld\n",
    reason,targetLeftRPM,targetRightRPM,leftRPM,rightRPM,leftPWM,rightPWM,
    (long)lastFault.countsLeft,(long)lastFault.countsRight);
}
void loadCalibration(){
  preferences.begin(CALIB_NAMESPACE,true);
  for(int i=0;i<6;i++){
    String low="min"+String(i),high="max"+String(i);
    sensorMin[i]=preferences.getInt(low.c_str(),4095);
    sensorMax[i]=preferences.getInt(high.c_str(),0);
  }
  lineLow=preferences.getBool("line-low",true);
  preferences.end();
}
void saveCalibration(){
  preferences.begin(CALIB_NAMESPACE,false);
  for(int i=0;i<6;i++){
    String low="min"+String(i),high="max"+String(i);
    preferences.putInt(low.c_str(),sensorMin[i]);preferences.putInt(high.c_str(),sensorMax[i]);
  }
  preferences.putBool("line-low",lineLow);preferences.end();
}
void calibrationLoop(){
  if(!isCalibrating)return;
  unsigned long elapsed=millis()-calibStartTime;
  if(elapsed<8000){
    for(int i=0;i<6;i++){
      int raw=analogRead(SENSOR_PINS[i]);sensorMin[i]=min(sensorMin[i],raw);sensorMax[i]=max(sensorMax[i],raw);
    }
    digitalWrite(BUZZER,elapsed%400<20?HIGH:LOW);return;
  }
  isCalibrating=false;digitalWrite(BUZZER,LOW);
  if(!calibrationValid()){failMotion("Calibration failed: sweep all six eyes across floor and line");return;}
  saveCalibration();doneBeepUntil=millis()+400;
  Serial.println("Test calibration saved; production calibration unchanged.");
}
const char* stageName(){
  if(pulseActive)return "motor_pulse";
  return motionStage==FOLLOW?"follow":motionStage==LIFT_WAIT?"lift_wait":motionStage==LOWER_WAIT?"lower_wait":motionStage==TURN_180?"turn_180":motionStage==TURN_SETTLE?"turn_settle":"align_left";
}
void sendStatus(int status,bool ok,const String& message){
  StaticJsonDocument<4096> doc;
  doc["ok"]=ok;doc["message"]=message;doc["firmware"]="standalone-line-test-v1";
  doc["ip"]=WiFi.softAPIP().toString();doc["target"]=autoTargetLine;
  doc["tracking_mode"]=trackingMode;doc["branch_taken"]=branchTaken;doc["branch_turn_committed"]=branchTurnCommitted;doc["branch_turn_degrees"]=branchTaken?branchTurnAngle():0;doc["branch_approach_mm"]=branchTaken&&!branchTurnCommitted?branchApproachDistanceMm():0;doc["branch_line_cleared"]=branchCenterCleared;
  int activeSensors=0;for(int i=0;i<6;i++)if(onLine(i))activeSensors++;doc["active_sensors"]=activeSensors;
  doc["busy"]=!missionFinished;doc["continuous"]=continuousTest;
  doc["motor_test"]=pulseActive;doc["motion_stage"]=stageName();
  doc["motion_fault"]=motionFault;doc["remote_stopped"]=remoteStopped;
  doc["obstacle_paused"]=obstaclePaused;doc["calibrating"]=isCalibrating;
  doc["calibration_valid"]=calibrationValid();
  doc["calibration_remaining"]=isCalibrating?max(0.0f,(8000.0f-(millis()-calibStartTime))/1000.0f):0.0f;
  doc["line_polarity"]=lineLow?"low":"high";
  uint32_t left,right;readEncoderCounts(left,right);
  doc["encoder_left"]=static_cast<int32_t>(left);doc["encoder_right"]=static_cast<int32_t>(right);
  doc["rpm_left"]=fabsf(leftRPM)<0.01f?0.0f:leftRPM;doc["rpm_right"]=fabsf(rightRPM)<0.01f?0.0f:rightRPM;
  doc["target_rpm_left"]=targetLeftRPM;doc["target_rpm_right"]=targetRightRPM;
  doc["pwm_left"]=leftPWM;doc["pwm_right"]=rightPWM;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  doc["pwm_readback_left"]=ledcRead(ENA);doc["pwm_readback_right"]=ledcRead(ENB);
  doc["pwm_hz_left"]=ledcReadFreq(ENA);doc["pwm_hz_right"]=ledcReadFreq(ENB);
#endif
  doc["pwm_base"]=Motion::BASE_PWM;doc["pwm_max"]=Motion::MAX_PWM;doc["turn_degrees"]=turnAngle;
  doc["returning"]=returningJourney;doc["tracking"]=trackingMode;
  JsonArray sensors=doc.createNestedArray("sensors");
  for(int i=0;i<6;i++){
    int raw=analogRead(SENSOR_PINS[i]);int norm=TestLogic::normalize(raw,sensorMin[i],sensorMax[i],lineLow);
    JsonObject eye=sensors.createNestedObject();eye["raw"]=raw;eye["min"]=sensorMin[i];eye["max"]=sensorMax[i];
    eye["normalized"]=norm;eye["on_line"]=norm>600;
  }
  if(lastFault.valid){
    JsonObject fault=doc.createNestedObject("last_fault");fault["reason"]=lastFault.reason;
    fault["elapsed_ms"]=lastFault.elapsed;fault["encoder_delta_left"]=lastFault.countsLeft;fault["encoder_delta_right"]=lastFault.countsRight;
    fault["rpm_left"]=lastFault.rpmLeft;fault["rpm_right"]=lastFault.rpmRight;
    fault["target_rpm_left"]=lastFault.targetLeft;fault["target_rpm_right"]=lastFault.targetRight;
    fault["pwm_left"]=lastFault.pwmLeft;fault["pwm_right"]=lastFault.pwmRight;fault["turn_degrees"]=lastFault.angle;
  }else doc["last_fault"]=nullptr;
  if(lastPulse.valid){
    JsonObject pulse=doc.createNestedObject("last_motor_test");pulse["side"]=lastPulse.side==1?"left":lastPulse.side==2?"right":"both";
    pulse["elapsed_ms"]=lastPulse.elapsed;pulse["command_pwm"]=200;
    pulse["encoder_delta_left"]=lastPulse.countsLeft;pulse["encoder_delta_right"]=lastPulse.countsRight;
  }else doc["last_motor_test"]=nullptr;
  if(doc.overflowed()){server.send(500,"application/json","{\"ok\":false,\"error\":\"Telemetry buffer full\"}");return;}
  String response;serializeJson(doc,response);server.sendHeader("Cache-Control","no-store");
  server.send(status,"application/json",response);
}
void stopTest(){
  bool wasCalibrating=isCalibrating;
  if(pulseActive){
    uint32_t left,right;readEncoderCounts(left,right);
    lastPulse.valid=true;lastPulse.side=pulseSide;lastPulse.elapsed=millis()-pulseStarted;
    lastPulse.countsLeft=static_cast<int32_t>(left-runStartLeft);
    lastPulse.countsRight=static_cast<int32_t>(right-runStartRight);
  }
  pulseActive=false;continuousTest=false;isCalibrating=false;
  missionFinished=true;remoteStopped=true;motionStage=FOLLOW;finishAfterAlignment=false;alignSettleSince=0;
  motorStop();linePID.reset();digitalWrite(BUZZER,LOW);doneBeepUntil=obstacleBuzzStarted=0;
  if(wasCalibrating)loadCalibration();
}
void prepareRun(){
  motorStop();linePID.reset();motionStage=FOLLOW;
  phasePausedSince=branchExitSince=0;lastLineControl=millis();
  trackingMode="center";branchTaken=false;branchTurnCommitted=false;branchLineSeen=false;branchCenterCleared=false;lostLineHandled=false;
  lostLineTime=branchZoneStart=branchSearchStart=branchSettleUntil=0;returningJourney=false;turnAngle=0;
  inventoryPaused=false;remoteStopped=false;missionFinished=false;finishAfterAlignment=false;alignSettleSince=0;
  readEncoderCounts(runStartLeft,runStartRight);runStarted=millis();
}
bool readyToRun(){
  return missionFinished&&!isCalibrating&&!pulseActive&&motionFault.length()==0&&!obstaclePaused;
}
bool startMission(const String& target,bool continuous){
  if((target!="A"&&target!="B"&&target!="C")||!readyToRun()||!calibrationValid())return false;
  bool linePresent=false;for(int i=0;i<6;i++)if(onLine(i))linePresent=true;
  if(!linePresent)return false;
  prepareRun();continuousTest=continuous;pulseActive=false;autoTargetLine=target;
  Serial.printf("Local test started: %s, continuous=%d\n",target.c_str(),continuous);
  return true;
}
void pulseLoop(){
  if(!pulseActive)return;
  if(remoteStopped||obstaclePaused||motionFault.length()>0||TestLogic::pulseExpired(millis(),pulseStarted)){
    stopTest();
  }
}
void handleSetLine(){
  if(startMission(server.arg("target"),false))sendStatus(200,true,"Da bat dau tuyen test di-ve");
  else sendStatus(409,false,"Can xe ranh, khong loi/vat can, calib hop le va cam bien thay line");
}
void handleFollow(){
  if(startMission("B",true))sendStatus(200,true,"Dang bam line lien tuc; mat line 800 ms se dung");
  else sendStatus(409,false,"Can xe ranh, khong loi/vat can, calib hop le va cam bien thay line");
}
void handleStartCalib(){
  if(!missionFinished||isCalibrating||pulseActive||motionFault.length()>0){sendStatus(409,false,"Dung test va xoa loi truoc khi calib");return;}
  motorStop();isCalibrating=true;calibStartTime=millis();
  for(int i=0;i<6;i++){sensorMin[i]=4095;sensorMax[i]=0;}
  sendStatus(200,true,"Calib 8 giay: quet ca 6 mat qua nen va vach");
}
void handleStop(){stopTest();sendStatus(200,true,"Da dung va huy test cuc bo; khong co don Pi nao bi thay doi");}
void handleClearFault(){
  if(!missionFinished||isCalibrating||pulseActive){sendStatus(409,false,"Nhan DUNG / HUY TEST truoc");return;}
  motorStop();linePID.reset();motionFault="";remoteStopped=false;
  sendStatus(200,true,"Da xoa loi; xe van dung cho lenh moi");
}
void handleSettings(){
  if(!missionFinished||isCalibrating||pulseActive||motionFault.length()>0){sendStatus(409,false,"Chi doi cau hinh khi xe da dung va khong loi");return;}
  String polarity=server.arg("polarity");
  if(polarity!="low"&&polarity!="high"){sendStatus(400,false,"polarity phai la low hoac high");return;}
  lineLow=polarity=="low";
  preferences.begin(CALIB_NAMESPACE,false);preferences.putBool("line-low",lineLow);preferences.end();
  sendStatus(200,true,"Da luu chieu cam bien; kiem tra vung vach co gia tri >500");
}
void handleMotorTest(){
  if(!readyToRun()){sendStatus(409,false,"Dung test, xoa loi va kiem tra vat can truoc");return;}
  String side=server.arg("side");
  if(side!="left"&&side!="right"&&side!="both"){sendStatus(400,false,"Chon left/right/both");return;}
  prepareRun();continuousTest=false;autoTargetLine="B";
  pulseSide=side=="left"?1:side=="right"?2:0;pulseActive=true;pulseStarted=millis();lastPulse.valid=false;
  motorDrive(pulseSide!=2?Motion::BASE_RPM:0,pulseSide!=1?Motion::BASE_RPM:0);
  sendStatus(200,true,"Test PWM 200 toi da 0,8 giay; tu dung");
}
void setup(){
  Serial.begin(115200);
  pinMode(ENA,OUTPUT);pinMode(ENB,OUTPUT);pinMode(IN1,OUTPUT);pinMode(IN2,OUTPUT);pinMode(IN3,OUTPUT);pinMode(IN4,OUTPUT);
  for(int i=0;i<6;i++)pinMode(SENSOR_PINS[i],INPUT);
  pinMode(TRIG,OUTPUT);pinMode(ECHO,INPUT);pinMode(BUZZER,OUTPUT);digitalWrite(BUZZER,LOW);
  liftServo.attach(SERVO);servoDown();motorStop();
  pinMode(ENC_LEFT_A,INPUT_PULLUP);pinMode(ENC_LEFT_B,INPUT_PULLUP);
  pinMode(ENC_RIGHT_A,INPUT_PULLUP);pinMode(ENC_RIGHT_B,INPUT_PULLUP);
  leftAB=(digitalRead(ENC_LEFT_A)<<1)|digitalRead(ENC_LEFT_B);rightAB=(digitalRead(ENC_RIGHT_A)<<1)|digitalRead(ENC_RIGHT_B);
  attachInterrupt(digitalPinToInterrupt(ENC_LEFT_A),leftEncoderISR,CHANGE);attachInterrupt(digitalPinToInterrupt(ENC_LEFT_B),leftEncoderISR,CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_RIGHT_A),rightEncoderISR,CHANGE);attachInterrupt(digitalPinToInterrupt(ENC_RIGHT_B),rightEncoderISR,CHANGE);
  readEncoderCounts(sampledLeft,sampledRight);lastControl=lastLineControl=millis();loadCalibration();
  WiFi.mode(WIFI_AP);WiFi.softAPConfig(IPAddress(192,168,4,1),IPAddress(192,168,4,1),IPAddress(255,255,255,0));
  if(!WiFi.softAP(TEST_SSID,TEST_PASSWORD)){failMotion("Cannot start test Wi-Fi AP");}
  server.on("/",HTTP_GET,[]{server.send_P(200,"text/html; charset=utf-8",TEST_UI);});
  server.on("/health",HTTP_GET,[]{sendStatus(200,true,"Standalone test; no Pi or cloud");});
  server.on("/setLine",HTTP_POST,handleSetLine);server.on("/setLine",HTTP_GET,handleSetLine);
  server.on("/startCalib",HTTP_POST,handleStartCalib);server.on("/startCalib",HTTP_GET,handleStartCalib);
  server.on("/follow",HTTP_POST,handleFollow);server.on("/motorTest",HTTP_POST,handleMotorTest);
  server.on("/stop",HTTP_POST,handleStop);server.on("/clearFault",HTTP_POST,handleClearFault);
  server.on("/settings",HTTP_POST,handleSettings);
  server.onNotFound([]{server.send(404,"application/json","{\"ok\":false,\"error\":\"Not found\"}");});server.begin();
  Serial.println("Standalone test: HUET_TEST / 12345678 -> http://192.168.4.1");
}
void loop(){
  server.handleClient();calibrationLoop();checkObstacle();pulseLoop();
  obstacleBuzzerLoop();
  if(doneBeepUntil){
    if(static_cast<int32_t>(doneBeepUntil-millis())>0)digitalWrite(BUZZER,HIGH);
    else{doneBeepUntil=0;digitalWrite(BUZZER,LOW);}
  }
  followLine();updateWheelControl();delay(2);
}
