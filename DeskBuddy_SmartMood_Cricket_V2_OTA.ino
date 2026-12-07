/*
 LStech Smart DeskBuddy - ESP32-C3 Super Mini
 OLED SSD1306 128x64 I2C 0x3C: SDA=GPIO0, SCL=GPIO1
 TTP223 touch=GPIO3 (HIGH when touched), active buzzer=GPIO10
 Libraries: Adafruit GFX, Adafruit SSD1306, ArduinoJson v7
*/
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define OLED_SDA 0
#define OLED_SCL 1
#define TOUCH_PIN 3
#define BUZZER_PIN 10
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
WebServer server(80);
Preferences prefs;

// Wi-Fi credentials are entered from the phone and stored in ESP32 NVS.
const char* WIFI_SETUP_SSID = "LStech-DeskBuddy-Setup";
const char* WIFI_SETUP_PASSWORD = "DeskBuddy123"; // Change this after initial setup if desired.
const char* FIRMWARE_VERSION = "2.0.0";
const char* OTA_MANIFEST_URL = "https://raw.githubusercontent.com/anand199108/LStech-Smart-DeskBuddy/main/manifest.json";
const char* ONLINE_FIRMWARE_URL = "https://github.com/anand199108/LStech-Smart-DeskBuddy/releases/latest/download/DeskBuddy_V2.bin";
bool wifiSetupMode = false;
bool localUpdateInProgress = false;
String otaMessage = "Not checked";
const char* WEATHER_URL =
 "https://api.open-meteo.com/v1/forecast?latitude=26.85&longitude=80.95"
 "&current=temperature_2m,weather_code&timezone=Asia%2FKolkata";
// Get a free API key from https://cricketdata.org/ and paste it here.
const char* CRICKET_API_KEY = "PASTE_CRICKETDATA_API_KEY_HERE";
const unsigned long CRICKET_REFRESH_MS = 120000UL; // refresh every 2 minutes

const char* moodNames[] = {"HAPPY","SAD","ANGRY","SLEEPY","LOVE","SURPRISE","ENERGY","COOL","CONFUSED"};
const uint8_t MOOD_COUNT = 9;
int mood = 0;
bool blinkState = false;
bool moodAnimationEnabled = true;
unsigned long lastAutoMoodAt = 0;

enum ScreenMode { CLOCK_SCREEN, ALARM_SCREEN, STOPWATCH_SCREEN, CRICKET_SCREEN, MOOD_SCREEN };
ScreenMode screenMode = CLOCK_SCREEN;

// Touch handling: long press fires at 2000 ms while finger is still down.
bool touchPressed = false, longPressHandled = false;
unsigned long pressStart = 0, lastTouchTime = 0;
unsigned long lastBlinkTime = 0;
const unsigned long debounceTime = 45, longPressTime = 2000;

// Buzzer
bool buzzerOn = false;
unsigned long buzzerOffAt = 0;
bool alarmRinging = false, alarmToneState = false;
unsigned long lastAlarmToneAt = 0;

void beep(unsigned long ms=100) {
  digitalWrite(BUZZER_PIN, HIGH);
  buzzerOn = true;
  buzzerOffAt = millis() + ms;
}
void updateBuzzer() {
  if (!alarmRinging && buzzerOn && (long)(millis()-buzzerOffAt)>=0) {
    digitalWrite(BUZZER_PIN, LOW); buzzerOn=false;
  }
}
void updateAlarmSound() {
  if (!alarmRinging) return;
  unsigned long now=millis(), interval=alarmToneState?180:260;
  if (now-lastAlarmToneAt>=interval) {
    lastAlarmToneAt=now; alarmToneState=!alarmToneState;
    digitalWrite(BUZZER_PIN,alarmToneState?HIGH:LOW); buzzerOn=alarmToneState;
  }
}

// Weather
float temperature=0;
int weatherCode=-1;
bool weatherReady=false;
bool cricketReady=false;
String cricketLine1="Cricket score";
String cricketLine2="API key required";
String cricketMatchStatus="No live match";
String cricketNames[10], cricketScores[10], cricketStatuses[10];
uint8_t cricketMatchCount=0, cricketMatchIndex=0;
unsigned long lastCricketUpdate=0;
const char* weatherDescription() {
  if(weatherCode==0)return "CLEAR";
  if(weatherCode<=3)return "CLOUD";
  if(weatherCode==45||weatherCode==48)return "FOG";
  if(weatherCode>=51&&weatherCode<=67)return "RAIN";
  if(weatherCode>=71&&weatherCode<=77)return "SNOW";
  if(weatherCode>=80&&weatherCode<=82)return "RAIN";
  if(weatherCode>=85&&weatherCode<=86)return "SNOW";
  if(weatherCode>=95)return "STORM";
  return "CLOUD";
}
void drawWeatherIcon(int x,int y,int c) {
  if(c==0) {
    display.drawCircle(x+7,y+7,4,SSD1306_WHITE);
    for(int i=0;i<8;i++){float a=i*0.785398f;display.drawLine(x+7+cos(a)*6,y+7+sin(a)*6,x+7+cos(a)*9,y+7+sin(a)*9,SSD1306_WHITE);}
  } else if(c==45||c==48) {
    display.drawLine(x,y+4,x+14,y+4,SSD1306_WHITE);display.drawLine(x+2,y+8,x+12,y+8,SSD1306_WHITE);display.drawLine(x,y+12,x+14,y+12,SSD1306_WHITE);
  } else {
    display.fillCircle(x+5,y+7,4,SSD1306_WHITE);display.fillCircle(x+10,y+7,4,SSD1306_WHITE);display.fillRoundRect(x+2,y+7,12,5,2,SSD1306_WHITE);
    if((c>=51&&c<=67)||(c>=80&&c<=82)){display.drawLine(x+5,y+12,x+3,y+15,SSD1306_WHITE);display.drawLine(x+11,y+12,x+9,y+15,SSD1306_WHITE);}
    if(c>=95)display.drawLine(x+8,y+11,x+5,y+15,SSD1306_WHITE);
  }
}
void updateWeather() {
  if(WiFi.status()!=WL_CONNECTED)return;
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setTimeout(7000);
  if(!http.begin(client,WEATHER_URL))return;
  int rc=http.GET();
  if(rc==HTTP_CODE_OK){
    JsonDocument doc;
    if(!deserializeJson(doc,http.getString())){
      temperature=doc["current"]["temperature_2m"]|0.0;
      weatherCode=doc["current"]["weather_code"]|-1;
      weatherReady=weatherCode>=0;
    }
  }
  http.end();
}

// ---------------- CRICKET LIVE SCORE ----------------
void showSelectedCricketMatch() {
  if (cricketMatchCount == 0) {
    cricketReady=false; cricketLine1="No live match"; cricketLine2="Check later";
    cricketMatchStatus="No live match"; return;
  }
  cricketMatchIndex %= cricketMatchCount;
  cricketLine1=cricketNames[cricketMatchIndex];
  cricketLine2=cricketScores[cricketMatchIndex];
  cricketMatchStatus=cricketStatuses[cricketMatchIndex];
  cricketReady=true;
}
void requestCricketRefresh();
void nextCricketMatch() {
  if (cricketMatchCount > 1) {
    cricketMatchIndex=(cricketMatchIndex+1)%cricketMatchCount;
    showSelectedCricketMatch();
  } else {
    cricketLine1 = "Searching matches";
    cricketLine2 = "Please wait...";
    requestCricketRefresh();
  }
}
void updateCricketScore() {
  if (WiFi.status()!=WL_CONNECTED) return;
  String key=String(CRICKET_API_KEY);
  if (key.length()<12 || key.indexOf("PASTE_")>=0) {
    cricketReady=false; cricketLine1="Add Cricket API key"; cricketLine2="See mobile setup note";
    lastCricketUpdate=millis(); return;
  }
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setTimeout(9000);
  String url="https://api.cricapi.com/v1/currentMatches?apikey="+key+"&offset=0";
  if(!http.begin(client,url)) return;
  int rc=http.GET();
  if(rc==HTTP_CODE_OK) {
    JsonDocument doc;
    if(!deserializeJson(doc,http.getString())) {
      cricketMatchCount=0;
      JsonArray matches=doc["data"].as<JsonArray>();
      for(JsonObject m:matches) {
        String status=m["status"]|"", low=status; low.toLowerCase();
        JsonArray scores=m["score"].as<JsonArray>();
        bool live=(low.indexOf("live")>=0 || low.indexOf("in progress")>=0 ||
                   low.indexOf("need")>=0 || (low.indexOf("won")<0 && scores.size()>0));
        if(!live || cricketMatchCount>=10) continue;
        String name=m["name"]|"Cricket match", teams="";
        JsonArray ta=m["teams"].as<JsonArray>();
        for(JsonVariant v:ta){if(teams.length())teams+=" vs ";teams+=v.as<String>();}
        String sc="";
        for(JsonObject z:scores) {
          if(sc.length())sc+=" ";
          String overs=z["o"] | String("0");
          sc+=String((int)(z["r"]|0))+"/"+String((int)(z["w"]|0))+" ("+overs+" ov)";
        }
        cricketNames[cricketMatchCount]=teams.length()?teams:name;
        cricketScores[cricketMatchCount]=sc.length()?sc:status;
        cricketStatuses[cricketMatchCount]=status;
        cricketMatchCount++;
      }
      if(cricketMatchIndex>=cricketMatchCount)cricketMatchIndex=0;
      showSelectedCricketMatch();
    }
  }
  http.end();
  lastCricketUpdate=millis();
}

volatile bool cricketFetchInProgress = false;
void cricketFetchTask(void *parameter) {
  updateCricketScore();
  cricketFetchInProgress = false;
  vTaskDelete(NULL);
}
void requestCricketRefresh() {
  if (WiFi.status()!=WL_CONNECTED || cricketFetchInProgress) return;
  cricketFetchInProgress = true;
  BaseType_t ok = xTaskCreate(cricketFetchTask, "cricketFetch", 8192, NULL, 1, NULL);
  if (ok != pdPASS) cricketFetchInProgress = false;
}

// Alarm settings saved in ESP32 NVS
bool alarmEnabled=false, alarmDaily=true, snoozeActive=false;
int alarmHour=7, alarmMinute=0, alarmYear=2026, alarmMonth=1, alarmDay=1;
time_t snoozeEpoch=0;
int lastAlarmDayKey=-1;

void saveAlarm() {
  prefs.begin("deskbuddy",false);
  prefs.putBool("enabled",alarmEnabled); prefs.putBool("daily",alarmDaily);
  prefs.putInt("hour",alarmHour); prefs.putInt("minute",alarmMinute);
  prefs.putInt("year",alarmYear); prefs.putInt("month",alarmMonth); prefs.putInt("day",alarmDay);
  prefs.putBool("moodAuto",moodAnimationEnabled);
  prefs.end();
}
void loadAlarm() {
  prefs.begin("deskbuddy",true);
  alarmEnabled=prefs.getBool("enabled",false); alarmDaily=prefs.getBool("daily",true);
  alarmHour=prefs.getInt("hour",7); alarmMinute=prefs.getInt("minute",0);
  alarmYear=prefs.getInt("year",2026); alarmMonth=prefs.getInt("month",1); alarmDay=prefs.getInt("day",1);
  moodAnimationEnabled=prefs.getBool("moodAuto",true);
  prefs.end();
  if(alarmHour<0||alarmHour>23)alarmHour=7;
  if(alarmMinute<0||alarmMinute>59)alarmMinute=0;
}
int makeDateKey(const tm& t){return (t.tm_year+1900)*10000+(t.tm_mon+1)*100+t.tm_mday;}
bool alarmDateMatches(const tm& t){
  return alarmDaily||(t.tm_year+1900==alarmYear&&t.tm_mon+1==alarmMonth&&t.tm_mday==alarmDay);
}
void disableAlarmNow() {
  alarmRinging=false; alarmEnabled=false; snoozeActive=false;
  digitalWrite(BUZZER_PIN,LOW);buzzerOn=false;saveAlarm();beep(300);
}
void snoozeAlarm() {
  alarmRinging=false;snoozeActive=true;snoozeEpoch=time(nullptr)+300;
  digitalWrite(BUZZER_PIN,LOW);buzzerOn=false;beep(100);
}
void checkAlarm() {
  if(alarmRinging)return;
  time_t now=time(nullptr); if(now<1700000000)return;
  if(snoozeActive){if(now>=snoozeEpoch){snoozeActive=false;alarmRinging=true;lastAlarmToneAt=millis();alarmToneState=false;screenMode=ALARM_SCREEN;}return;}
  if(!alarmEnabled)return;
  tm t;if(!getLocalTime(&t,5))return;
  if(!alarmDateMatches(t)||t.tm_hour!=alarmHour||t.tm_min!=alarmMinute)return;
  int key=makeDateKey(t);if(key==lastAlarmDayKey)return;
  lastAlarmDayKey=key;alarmRinging=true;lastAlarmToneAt=millis();alarmToneState=false;screenMode=ALARM_SCREEN;
  if(!alarmDaily){alarmEnabled=false;saveAlarm();}
}

// Stopwatch
bool swRunning=false;
unsigned long swStart=0,swAccum=0;
unsigned long swElapsed(){return swAccum+(swRunning?millis()-swStart:0);}
void swToggle(){if(swRunning){swAccum+=millis()-swStart;swRunning=false;}else{swStart=millis();swRunning=true;}}
void swReset(){swRunning=false;swAccum=0;}
String swString(){
  unsigned long s=swElapsed()/1000;char b[20];
  snprintf(b,sizeof(b),"%02lu:%02lu:%02lu",s/3600,(s/60)%60,s%60);return String(b);
}

// OLED drawing
void drawBrand(){
  display.setTextSize(1);display.setTextColor(SSD1306_WHITE);
  const char* brand="LStech Lab";int16_t x,y;uint16_t w,h;
  display.getTextBounds(brand,0,0,&x,&y,&w,&h);display.setCursor((128-w)/2,2);display.print(brand);
  display.drawLine(0,12,127,12,SSD1306_WHITE);
}
void drawClock(){
  tm t;display.clearDisplay();display.setTextColor(SSD1306_WHITE);drawBrand();
  if(getLocalTime(&t,5)){
    static bool colon=false;colon=!colon;display.setTextSize(3);display.setCursor(19,16);
    display.printf("%02d%c%02d",t.tm_hour,colon?':':' ',t.tm_min);
    const char* months[]={"JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC"};
    const char* days[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};
    display.setTextSize(1);display.setCursor(2,44);display.printf("%02d %s %04d",t.tm_mday,months[t.tm_mon],t.tm_year+1900);
    display.setCursor(101,44);display.print(days[t.tm_wday]);
  }else{display.setTextSize(2);display.setCursor(12,20);display.print("--:--");display.setTextSize(1);display.setCursor(20,42);display.print("Time sync pending");}
  display.setTextSize(1);display.setCursor(2,56);display.print("LUCKNOW");
  if(weatherReady){drawWeatherIcon(78,47,weatherCode);display.setCursor(108,57);display.printf("%.0fC",temperature);}
  else{display.setCursor(91,57);display.print("Weather...");}
  display.display();
}
void drawEye(int x,int y,bool angry,bool sleepy,bool love){
  if(sleepy||blinkState){display.drawLine(x-10,y,x+10,y,SSD1306_WHITE);return;}
  if(love){display.fillCircle(x-3,y-2,3,SSD1306_WHITE);display.fillCircle(x+3,y-2,3,SSD1306_WHITE);display.fillTriangle(x-6,y,x+6,y,x,y+7,SSD1306_WHITE);return;}
  if(angry)display.fillTriangle(x-10,y-5,x+10,y+2,x+10,y+6,SSD1306_WHITE);
  else display.fillRoundRect(x-10,y-9,20,19,4,SSD1306_WHITE);
}
void drawMood(){
  display.clearDisplay();display.setTextColor(SSD1306_WHITE);drawBrand();
  int y=32;bool angry=mood==2,sleepy=mood==3,love=mood==4;
  if(mood==7){display.fillRoundRect(20,23,40,16,4,SSD1306_WHITE);display.fillRoundRect(68,23,40,16,4,SSD1306_WHITE);}
  else if(mood==5){display.drawCircle(39,y,12,SSD1306_WHITE);display.drawCircle(89,y,12,SSD1306_WHITE);display.fillCircle(39,y,4,SSD1306_WHITE);display.fillCircle(89,y,4,SSD1306_WHITE);}
  else if(mood==6){display.fillCircle(39,y,9,SSD1306_WHITE);display.fillCircle(89,y,9,SSD1306_WHITE);}
  else{drawEye(39,y,angry,sleepy,love);drawEye(89,y,angry,sleepy,love);}
  if(mood==0){display.drawLine(54,48,64,52,SSD1306_WHITE);display.drawLine(64,52,74,48,SSD1306_WHITE);}
  else if(mood==1){display.drawLine(54,52,64,47,SSD1306_WHITE);display.drawLine(64,47,74,52,SSD1306_WHITE);}
  else if(mood==4||mood==5)display.drawCircle(64,49,5,SSD1306_WHITE);
  else if(mood==8){display.drawLine(54,50,62,47,SSD1306_WHITE);display.drawLine(62,47,74,51,SSD1306_WHITE);}
  else display.drawLine(55,50,73,50,SSD1306_WHITE);
  display.setTextSize(1);display.setCursor(48,57);display.print(moodNames[mood]);display.display();
}
void drawAlarm(){
  display.clearDisplay();display.setTextColor(SSD1306_WHITE);drawBrand();
  display.setTextSize(2);display.setCursor(15,19);display.print(alarmRinging?"ALARM!":"ALARM");
  display.setTextSize(1);display.setCursor(12,42);display.printf("%02d:%02d  %s",alarmHour,alarmMinute,alarmDaily?"DAILY":"ONCE");
  display.setCursor(5,55);
  if(alarmRinging)display.print("Touch=Snooze Hold=OFF");
  else if(snoozeActive)display.print("Snoozed 5 minutes");
  else display.print(alarmEnabled?"ALARM ENABLED":"ALARM OFF");
  display.display();
}
void drawStopwatch(){
  unsigned long ms=swElapsed(),s=ms/1000;display.clearDisplay();display.setTextColor(SSD1306_WHITE);drawBrand();
  display.setTextSize(2);display.setCursor(16,20);display.printf("%02lu:%02lu:%02lu",s/3600,(s/60)%60,s%60);
  display.setTextSize(1);display.setCursor(43,43);display.printf(".%02lu",(ms%1000)/10);
  display.setCursor(23,56);display.print(swRunning?"RUNNING":"PAUSED");display.display();
}
void drawCricket(){
  display.clearDisplay();display.setTextColor(SSD1306_WHITE);drawBrand();
  display.setTextSize(1);display.setCursor(2,18);display.print("LIVE CRICKET");
  display.setCursor(2,31);String a=cricketLine1;if(a.length()>21)a=a.substring(0,21);display.print(a);
  display.setTextSize(2);display.setCursor(2,43);String b=cricketReady?cricketLine2:"No live score";if(b.length()>13)b=b.substring(0,13);display.print(b);
  display.display();
}
void drawScreen(){
  if(screenMode==CLOCK_SCREEN)drawClock();
  else if(screenMode==ALARM_SCREEN)drawAlarm();
  else if(screenMode==STOPWATCH_SCREEN)drawStopwatch();
  else if(screenMode==CRICKET_SCREEN)drawCricket();
  else drawMood();
}
void changeScreen(){
  if(alarmRinging){disableAlarmNow();screenMode=ALARM_SCREEN;drawScreen();return;}
  screenMode=(ScreenMode)((screenMode+1)%5);beep(250);drawScreen();
}
void shortTouch(){
  if(alarmRinging){snoozeAlarm();screenMode=ALARM_SCREEN;drawScreen();return;}
  beep(80);
  if(screenMode==MOOD_SCREEN)mood=(mood+1)%MOOD_COUNT;
  else if(screenMode==STOPWATCH_SCREEN)swToggle();
  else if(screenMode==CRICKET_SCREEN)nextCricketMatch();
  drawScreen();
}
void handleTouch(){
  unsigned long n=millis();bool t=digitalRead(TOUCH_PIN);
  if(t&&!touchPressed&&n-lastTouchTime>=debounceTime){touchPressed=true;longPressHandled=false;pressStart=n;}
  if(t&&touchPressed&&!longPressHandled&&n-pressStart>=longPressTime){
    longPressHandled=true;lastTouchTime=n;changeScreen();
  }
  if(!t&&touchPressed){
    unsigned long duration=n-pressStart;touchPressed=false;lastTouchTime=n;
    if(!longPressHandled&&duration>=debounceTime)shortTouch();
  }
}

// Embedded mobile web page
const char PAGE[] PROGMEM=R"HTML(
<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>LStech DeskBuddy</title><style>
*{box-sizing:border-box}body{margin:0;background:#101522;color:#f4f7fb;font-family:Arial;padding:16px}
main{max-width:500px;margin:auto}h1{font-size:22px}.card{background:#1b2638;border:1px solid #34445c;border-radius:16px;padding:16px;margin:13px 0}
label{display:block;color:#aab6c8;font-size:13px;margin:12px 0 6px}input,select{width:100%;padding:12px;border-radius:9px;background:#111a29;color:white;border:1px solid #46566e;font-size:16px}
button{padding:12px;border:0;border-radius:10px;background:#48d6a3;color:#092219;font-weight:bold;flex:1}.secondary{background:#34445c;color:white}.row{display:flex;gap:9px;margin-top:10px}.clock{font-size:34px;font-weight:bold;margin:8px 0}.muted{color:#aab6c8;font-size:13px}.status{color:#48d6a3}
.switch{display:flex;justify-content:space-between;align-items:center;margin:14px 0}.switch input{width:22px}
</style></head><body><main>
<h1>LStech Smart DeskBuddy <span class="status" id="conn">●</span></h1>
<div class="card"><div class="muted">Device time</div><div class="clock" id="clock">--:--:--</div><div class="muted" id="weather">Weather...</div></div>
<div class="card"><h3>Alarm Settings</h3>
<label>Alarm type</label><select id="mode" onchange="dateToggle()"><option value="daily">Daily</option><option value="once">One-time</option></select>
<div id="datewrap" style="display:none"><label>Date</label><input type="date" id="date"></div>
<label>Time</label><input type="time" id="time" value="07:00">
<div class="switch"><span>Alarm enabled</span><input type="checkbox" id="enabled"></div>
<div class="row"><button onclick="saveAlarm()">Save alarm</button><button class="secondary" onclick="alarmOff()">Turn OFF</button></div>
<p class="muted" id="alarmStatus">Loading...</p><p class="status" id="msg"></p></div>
<div class="card"><h3>Stopwatch</h3><div class="clock" id="sw">00:00:00</div><div class="row"><button onclick="sw('startpause')">Start / Pause</button><button class="secondary" onclick="sw('reset')">Reset</button></div><p class="muted" id="swstate">Paused</p></div>
<div class="card"><h3>Smart Mood Animation</h3><div class="switch"><span>Automatic mood ON/OFF</span><input type="checkbox" id="moodAuto" checked></div><p class="muted">06:00–22:00: Happy and Love. 22:00–06:00: Sleepy.</p><p class="status" id="moodStatus"></p></div>
<div class="card"><h3>Live Cricket Score</h3><div id="cricket" class="clock" style="font-size:20px">Loading...</div><div class="muted" id="cricketStatus">Score refreshes every 2 minutes</div><p class="muted">API key must be added in the Arduino sketch to enable live scores.</p></div>
<div class="card"><h3>Device Screen</h3><div class="row"><button class="secondary" onclick="screen('clock')">Clock</button><button class="secondary" onclick="screen('alarm')">Alarm</button></div><div class="row"><button class="secondary" onclick="screen('stopwatch')">Stopwatch</button><button class="secondary" onclick="screen('cricket')">Live Cricket</button></div>
<div class="row"><button class="secondary" onclick="screen('mood')">Mood</button><button onclick="nextMatch()">Next Match</button></div></div>
<div class="card"><h3>Wi-Fi Setup</h3><label>Wi-Fi network name (SSID)</label><input id="wifiSsid" maxlength="32" placeholder="Enter 2.4 GHz Wi-Fi name"><label>Wi-Fi password</label><input id="wifiPass" type="password" maxlength="64" placeholder="Enter Wi-Fi password"><div class="row"><button onclick="saveWifi()">Save Wi-Fi & restart</button></div><p class="muted">ESP32-C3 supports 2.4 GHz Wi-Fi only. Setup hotspot: LStech-DeskBuddy-Setup / DeskBuddy123</p></div>
<div class="card"><h3>Firmware Update</h3><div class="muted">Installed version: V2.0.0</div><label>Upload firmware .bin from phone</label><form method="POST" action="/update" enctype="multipart/form-data"><input type="file" name="firmware" accept=".bin" required><div class="row"><button type="submit">Install uploaded firmware</button></div></form><p class="muted">Keep power connected. Device restarts after a successful update.</p><div class="row"><button class="secondary" onclick="checkOnline()">Check online update</button><button onclick="installOnline()">Install online update</button></div><p class="status" id="otaStatus">Not checked</p></div>
<p class="muted">Phone and DeskBuddy must be connected to the same Wi-Fi network or the DeskBuddy setup hotspot.</p></main>
<script>
const $=x=>document.getElementById(x);let editing=false;
function dateToggle(){$('datewrap').style.display=$('mode').value==='once'?'block':'none';editing=true}
['time','date','enabled'].forEach(x=>$(x).addEventListener('input',()=>editing=true));
$('moodAuto').addEventListener('change',async()=>{try{let r=await req('/api/mood','POST',{enabled:$('moodAuto').checked});$('moodStatus').textContent=r.enabled?'Automatic moods ON':'Automatic moods OFF'}catch(e){$('moodStatus').textContent='Could not update mood setting'}});
async function req(url,method='GET',body=null){let o={method,headers:{'Content-Type':'application/json'}};if(body)o.body=JSON.stringify(body);let r=await fetch(url,o);if(!r.ok)throw Error('Request failed');return r.json()}
async function refresh(){try{let s=await req('/api/status');$('conn').textContent='● Connected';$('clock').textContent=s.time;$('weather').textContent=s.weather;$('alarmStatus').textContent=s.alarmStatus;$('sw').textContent=s.stopwatch;$('swstate').textContent=s.stopwatchRunning?'Running':'Paused';$('moodAuto').checked=s.moodAuto;$('moodStatus').textContent=s.moodAuto?'Automatic moods ON':'Automatic moods OFF';$('cricket').textContent=s.cricketLine1+'\n'+s.cricketLine2;$('cricketStatus').textContent=s.cricketStatus;
if(!editing){$('mode').value=s.daily?'daily':'once';dateToggleNoEdit();$('time').value=s.alarmTime;$('date').value=s.alarmDate;$('enabled').checked=s.enabled}
}catch(e){$('conn').textContent='● Offline'}}
function dateToggleNoEdit(){$('datewrap').style.display=$('mode').value==='once'?'block':'none'}
async function saveAlarm(){try{let daily=$('mode').value==='daily';await req('/api/alarm','POST',{daily,time:$('time').value,date:$('date').value,enabled:$('enabled').checked});editing=false;$('msg').textContent='Alarm saved';refresh()}catch(e){$('msg').textContent='Could not save alarm'}}
async function alarmOff(){try{await req('/api/alarm/off','POST',{});editing=false;$('enabled').checked=false;$('msg').textContent='Alarm OFF';refresh()}catch(e){}}
async function sw(action){try{await req('/api/stopwatch','POST',{action});refresh()}catch(e){}}
async function screen(name){try{await req('/api/screen','POST',{screen:name})}catch(e){}}
async function nextMatch(){try{await req('/api/cricket/next','POST',{});refresh()}catch(e){}}
async function saveWifi(){let ssid=$('wifiSsid').value.trim(),password=$('wifiPass').value;if(!ssid){alert('Enter Wi-Fi name');return}try{let r=await req('/api/wifi','POST',{ssid,password});$('otaStatus').textContent=r.message||'Saved; restarting';}catch(e){alert('Could not save Wi-Fi settings')}}
async function checkOnline(){try{let r=await req('/api/ota/check');$('otaStatus').textContent=r.message;}catch(e){$('otaStatus').textContent='Update check failed'}}
async function installOnline(){if(!confirm('Install online firmware now? Device will restart.'))return;try{$('otaStatus').textContent='Downloading and installing...';let r=await req('/api/ota/install','POST',{});$('otaStatus').textContent=r.message;}catch(e){$('otaStatus').textContent='Install failed; check power and internet'}}
refresh();setInterval(refresh,1000);
</script></body></html>
)HTML";

String timeText(){tm t;if(!getLocalTime(&t,5))return "Time not synced";char b[12];strftime(b,sizeof(b),"%H:%M:%S",&t);return String(b);}
String dateText(){tm t;if(!getLocalTime(&t,5))return "";char b[12];strftime(b,sizeof(b),"%Y-%m-%d",&t);return String(b);}
String alarmStatus(){if(alarmRinging)return "RINGING - touch to snooze; hold 2 sec to turn OFF";if(snoozeActive)return "SNOOZED - rings again in 5 minutes";if(!alarmEnabled)return "Alarm OFF";return alarmDaily?"Daily alarm ON":"One-time alarm ON";}
void sendDoc(JsonDocument& d){String out;serializeJson(d,out);server.send(200,"application/json",out);}
void apiStatus(){
  JsonDocument d;d["time"]=timeText();d["weather"]=weatherReady?String(weatherDescription())+" "+String(temperature,1)+" C":"Weather unavailable";
  d["enabled"]=alarmEnabled;d["daily"]=alarmDaily;char tb[6],db[11];snprintf(tb,sizeof(tb),"%02d:%02d",alarmHour,alarmMinute);snprintf(db,sizeof(db),"%04d-%02d-%02d",alarmYear,alarmMonth,alarmDay);
  d["alarmTime"]=tb;d["alarmDate"]=db;d["alarmStatus"]=alarmStatus();d["stopwatch"]=swString();d["stopwatchRunning"]=swRunning;d["moodAuto"]=moodAnimationEnabled;d["cricketLine1"]=cricketLine1;d["cricketLine2"]=cricketLine2;d["cricketStatus"]=cricketReady?cricketMatchStatus:(String(CRICKET_API_KEY).indexOf("PASTE_")>=0?"Add API key in sketch":"No live score available");sendDoc(d);
}
void apiSetAlarm(){
  JsonDocument d;if(deserializeJson(d,server.arg("plain"))){server.send(400,"application/json","{\"error\":\"Bad JSON\"}");return;}
  String ts=d["time"]|"";
  if(ts.length()!=5||ts.charAt(2)!=':'){server.send(400,"application/json","{\"error\":\"Time must be HH:MM\"}");return;}
  int h=ts.substring(0,2).toInt(),m=ts.substring(3,5).toInt();
  if(h>23||m>59){server.send(400,"application/json","{\"error\":\"Invalid time\"}");return;}
  bool daily=d["daily"]|true,enabled=d["enabled"]|false;int y=alarmYear,mo=alarmMonth,day=alarmDay;
  if(!daily){String ds=d["date"]|"";if(ds.length()!=10){server.send(400,"application/json","{\"error\":\"Choose date\"}");return;}
    y=ds.substring(0,4).toInt();mo=ds.substring(5,7).toInt();day=ds.substring(8,10).toInt();
    if(y<2024||mo<1||mo>12||day<1||day>31){server.send(400,"application/json","{\"error\":\"Invalid date\"}");return;}}
  alarmHour=h;alarmMinute=m;alarmDaily=daily;alarmYear=y;alarmMonth=mo;alarmDay=day;alarmEnabled=enabled;
  alarmRinging=false;snoozeActive=false;lastAlarmDayKey=-1;digitalWrite(BUZZER_PIN,LOW);buzzerOn=false;saveAlarm();
  JsonDocument r;r["ok"]=true;sendDoc(r);
}
void apiAlarmOff(){alarmEnabled=false;alarmRinging=false;snoozeActive=false;digitalWrite(BUZZER_PIN,LOW);buzzerOn=false;saveAlarm();JsonDocument d;d["ok"]=true;sendDoc(d);}
void apiStopwatch(){
  JsonDocument d;if(deserializeJson(d,server.arg("plain"))){server.send(400,"application/json","{}");return;}
  String a=d["action"]|"";if(a=="startpause")swToggle();else if(a=="reset")swReset();else{server.send(400,"application/json","{}");return;}
  JsonDocument r;r["ok"]=true;r["stopwatch"]=swString();sendDoc(r);
}
void apiMood(){
  JsonDocument d;if(deserializeJson(d,server.arg("plain"))){server.send(400,"application/json","{}");return;}
  moodAnimationEnabled=d["enabled"]|true;
  prefs.begin("deskbuddy",false);prefs.putBool("moodAuto",moodAnimationEnabled);prefs.end();
  JsonDocument r;r["ok"]=true;r["enabled"]=moodAnimationEnabled;sendDoc(r);
}
void apiNextMatch(){nextCricketMatch();if(screenMode==CRICKET_SCREEN)drawCricket();JsonDocument r;r["ok"]=true;r["match"]=cricketLine1;sendDoc(r);}
void apiScreen(){
  JsonDocument d;if(deserializeJson(d,server.arg("plain"))){server.send(400,"application/json","{}");return;}
  String s=d["screen"]|"";if(s=="clock")screenMode=CLOCK_SCREEN;else if(s=="alarm")screenMode=ALARM_SCREEN;else if(s=="stopwatch")screenMode=STOPWATCH_SCREEN;else if(s=="cricket")screenMode=CRICKET_SCREEN;else if(s=="mood")screenMode=MOOD_SCREEN;else{server.send(400,"application/json","{}");return;}
  drawScreen();JsonDocument r;r["ok"]=true;sendDoc(r);
}
// ---------------- Wi-Fi provisioning + OTA ----------------
String savedSSID(){prefs.begin("wifi",true);String v=prefs.getString("ssid","");prefs.end();return v;}
String savedPassword(){prefs.begin("wifi",true);String v=prefs.getString("pass","");prefs.end();return v;}
void startSetupAccessPoint(){
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(WIFI_SETUP_SSID,WIFI_SETUP_PASSWORD);
  wifiSetupMode=true;
  Serial.print("Wi-Fi setup AP: ");Serial.println(WIFI_SETUP_SSID);
  Serial.print("Open http://");Serial.println(WiFi.softAPIP());
}
void handleWifiSave(){
  JsonDocument d;
  if(deserializeJson(d,server.arg("plain"))){server.send(400,"application/json","{\"error\":\"Invalid JSON\"}");return;}
  String ssid=d["ssid"]|"", pass=d["password"]|"";
  ssid.trim();
  if(ssid.length()==0||ssid.length()>32||pass.length()>64){server.send(400,"application/json","{\"error\":\"Invalid SSID or password\"}");return;}
  prefs.begin("wifi",false);prefs.putString("ssid",ssid);prefs.putString("pass",pass);prefs.end();
  server.send(200,"application/json","{\"ok\":true,\"message\":\"Wi-Fi saved. Restarting...\"}");
  delay(700);ESP.restart();
}
String fetchManifest(String &version, String &url){
  if(WiFi.status()!=WL_CONNECTED)return "Wi-Fi is not connected";
  WiFiClientSecure client;client.setInsecure();HTTPClient http;http.setTimeout(12000);
  if(!http.begin(client,OTA_MANIFEST_URL))return "Could not start manifest request";
  int code=http.GET();String body=code==HTTP_CODE_OK?http.getString():"";http.end();
  if(code!=HTTP_CODE_OK)return "Manifest HTTP error: "+String(code);
  JsonDocument doc;if(deserializeJson(doc,body))return "Manifest JSON is invalid";
  version=doc["version"]|"";url=doc["url"]|ONLINE_FIRMWARE_URL;
  if(version.length()==0||url.length()==0)return "Manifest is missing version or URL";
  return "";
}
void apiOtaCheck(){
  String version,url,err=fetchManifest(version,url);JsonDocument r;
  if(err.length()){r["ok"]=false;r["message"]=err;}
  else {r["ok"]=true;r["version"]=version;r["current"]=FIRMWARE_VERSION;r["available"]=(version!=String(FIRMWARE_VERSION));r["message"]=(version==String(FIRMWARE_VERSION))?"DeskBuddy is up to date":"Update available: V"+version;}
  sendDoc(r);
}
void apiOtaInstall(){
  if(WiFi.status()!=WL_CONNECTED){server.send(503,"application/json","{\"ok\":false,\"message\":\"Wi-Fi not connected\"}");return;}
  String version,url,err=fetchManifest(version,url);
  if(err.length()){JsonDocument r;r["ok"]=false;r["message"]=err;sendDoc(r);return;}
  if(version==String(FIRMWARE_VERSION)){server.send(200,"application/json","{\"ok\":true,\"message\":\"Already up to date\"}");return;}
  WiFiClientSecure client;client.setInsecure();HTTPClient http;http.setTimeout(30000);http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if(!http.begin(client,url)){server.send(500,"application/json","{\"ok\":false,\"message\":\"Could not open firmware URL\"}");return;}
  int code=http.GET();
  if(code!=HTTP_CODE_OK){http.end();JsonDocument r;r["ok"]=false;r["message"]="Firmware download HTTP error: "+String(code);sendDoc(r);return;}
  int total=http.getSize();WiFiClient *stream=http.getStreamPtr();
  if(total<=0||!Update.begin(total)){http.end();server.send(500,"application/json","{\"ok\":false,\"message\":\"Invalid firmware size or not enough OTA space\"}");return;}
  size_t written=Update.writeStream(*stream);bool ok=(written==(size_t)total)&&Update.end(true);
  http.end();
  if(!ok){Update.abort();JsonDocument r;r["ok"]=false;r["message"]="Firmware write failed";sendDoc(r);return;}
  server.send(200,"application/json","{\"ok\":true,\"message\":\"Update installed. Restarting...\"}");delay(500);ESP.restart();
}
void handleFirmwareUpload(){
  HTTPUpload &upload=server.upload();
  if(upload.status==UPLOAD_FILE_START){localUpdateInProgress=true;Serial.printf("OTA upload: %s\\n",upload.filename.c_str());if(!Update.begin(UPDATE_SIZE_UNKNOWN))Update.printError(Serial);}
  else if(upload.status==UPLOAD_FILE_WRITE){if(Update.write(upload.buf,upload.currentSize)!=upload.currentSize)Update.printError(Serial);}
  else if(upload.status==UPLOAD_FILE_END){if(Update.end(true))Serial.printf("OTA upload complete: %u bytes\\n",upload.totalSize);else Update.printError(Serial);localUpdateInProgress=false;}
  else if(upload.status==UPLOAD_FILE_ABORTED){Update.abort();localUpdateInProgress=false;}
}

void startServer(){
  server.on("/",HTTP_GET,[]{server.send_P(200,"text/html",PAGE);});
  server.on("/api/status",HTTP_GET,apiStatus);
  server.on("/api/alarm",HTTP_POST,apiSetAlarm);
  server.on("/api/alarm/off",HTTP_POST,apiAlarmOff);
  server.on("/api/stopwatch",HTTP_POST,apiStopwatch);
  server.on("/api/screen",HTTP_POST,apiScreen);
  server.on("/api/mood",HTTP_POST,apiMood);
  server.on("/api/cricket/next",HTTP_POST,apiNextMatch);
  server.on("/api/wifi",HTTP_POST,handleWifiSave);
  server.on("/api/ota/check",HTTP_GET,apiOtaCheck);
  server.on("/api/ota/install",HTTP_POST,apiOtaInstall);
  server.on("/update",HTTP_POST,[]{bool ok=!Update.hasError();server.send(ok?200:500,"text/plain",ok?"Firmware updated. Restarting.":"Update failed");if(ok){delay(500);ESP.restart();}},handleFirmwareUpload);
  server.onNotFound([](){server.send(404,"text/plain","Not found");});
  server.begin();Serial.println("Web server started");
}

void setup(){
  Serial.begin(115200);pinMode(TOUCH_PIN,INPUT);pinMode(BUZZER_PIN,OUTPUT);digitalWrite(BUZZER_PIN,LOW);
  Wire.begin(OLED_SDA,OLED_SCL);
  if(!display.begin(SSD1306_SWITCHCAPVCC,0x3C)){Serial.println("OLED ERROR");while(true)delay(100);}
  loadAlarm();display.clearDisplay();drawBrand();display.setTextSize(1);display.setCursor(18,30);display.print("Starting DeskBuddy");display.display();
  WiFi.setAutoReconnect(true);
  String ssid=savedSSID(), password=savedPassword();
  if(ssid.length()){
    WiFi.mode(WIFI_STA);WiFi.begin(ssid.c_str(),password.c_str());
    unsigned long began=millis();while(WiFi.status()!=WL_CONNECTED && millis()-began<12000){delay(200);}
  }
  if(WiFi.status()!=WL_CONNECTED)startSetupAccessPoint();
  else {WiFi.mode(WIFI_STA);configTime(19800,0,"pool.ntp.org","time.google.com");}
  startServer();
  screenMode=CLOCK_SCREEN;drawScreen();beep(120);
  Serial.println("DeskBuddy V2 ready; use dashboard for Wi-Fi and OTA");
}
void loop(){
  unsigned long now=millis();handleTouch();updateBuzzer();updateAlarmSound();
  server.handleClient();
  static bool wifiWasConnected=false;
  if(WiFi.status()==WL_CONNECTED && !wifiWasConnected){
    wifiWasConnected=true;
    Serial.print("Open on mobile: http://");Serial.println(WiFi.localIP());
    configTime(19800,0,"pool.ntp.org","time.google.com");
    requestCricketRefresh();
  }
  if(WiFi.status()!=WL_CONNECTED)wifiWasConnected=false;
  checkAlarm();
  // Smart day/night moods: Happy and Love 06:00-22:00, Sleepy 22:00-06:00.
  static unsigned long moodOverlayUntil=0;
  static bool moodOverlayActive=false;
  static unsigned long lastDisplay=0;
  tm localTimeInfo;
  if(moodAnimationEnabled && screenMode==CLOCK_SCREEN && !moodOverlayActive && getLocalTime(&localTimeInfo,2) && now-lastAutoMoodAt>=20000){
    int mins=localTimeInfo.tm_hour*60+localTimeInfo.tm_min;
    if(mins>=360 && mins<1320) mood=(mood==0)?4:0; else mood=3;
    moodOverlayActive=true;moodOverlayUntil=now+2200;lastAutoMoodAt=now;drawMood();lastDisplay=now;
  }
  if(moodOverlayActive && (long)(now-moodOverlayUntil)>=0){moodOverlayActive=false;drawClock();lastDisplay=now;}
  if(screenMode==MOOD_SCREEN&&now-lastBlinkTime>=3500){
    blinkState=true;drawMood();delay(100);blinkState=false;lastBlinkTime=millis();
  }

  if(now-lastDisplay>=250 && !moodOverlayActive){
    if(screenMode==CLOCK_SCREEN&&now-lastDisplay>=1000){drawClock();lastDisplay=now;}
    else if(screenMode==ALARM_SCREEN){drawAlarm();lastDisplay=now;}
    else if(screenMode==STOPWATCH_SCREEN){drawStopwatch();lastDisplay=now;}
    else if(screenMode==CRICKET_SCREEN){drawCricket();lastDisplay=now;}
    else if(screenMode==MOOD_SCREEN&&now-lastDisplay>=3500){drawMood();lastDisplay=now;}
  }
  static unsigned long lastWeather=0;
  if(WiFi.status()==WL_CONNECTED && now-lastCricketUpdate>=CRICKET_REFRESH_MS){requestCricketRefresh();}
  if(WiFi.status()==WL_CONNECTED&&now-lastWeather>=1800000UL){updateWeather();lastWeather=millis();if(screenMode==CLOCK_SCREEN)drawClock();}
  delay(2);
}
