// Pico W (USB Serial) — Even-Bucket Calendar Bar + Due-Day Buzzer + Mute Button
// Dates arrive via USB Serial from a local webpage using website.
//
// Send from the webpage (or Serial Monitor):
//   "YYYY MM DD YYYY MM DD\n"
// Example:
//   2025 10 18 2025 10 23

#include <Arduino.h>
#include <math.h>

// ---------- USER PINS ----------
#define PIN_BUZZER  15
#define PIN_BUTTON  16
static const uint8_t BAR[10] = {14,17,18,19,20,21,22,26,27,28};

#define COMMON_ANODE false   
#define REVERSE_BAR  false   

// ---------- TIME SCALE ----------
// Real time: 86400; For demo, set to 10 (1 "day" = 2 s)
#define DAY_SECONDS 2UL

// ---------- Soft clock ----------
static unsigned long baselineMs = 0;
static uint64_t      baselineEpoch = 0;
static inline uint64_t epochNow(){
  return baselineEpoch + (millis() - baselineMs)/1000ULL;
}

// ---------- Date helpers ----------
static inline bool isLeap(int y){ return (y%4==0 && y%100!=0) || (y%400==0); }
static inline int mdays(int y,int m){
  static const int D[13]={0,31,28,31,30,31,30,31,31,30,31,30,31};
  return (m==2) ? (D[m] + (isLeap(y)?1:0)) : D[m];
}
static uint64_t ymdToStart(int y,int m,int d){
  uint64_t days=0; for(int Y=1970; Y<y; ++Y) days += isLeap(Y)?366:365;
  for(int M=1; M<m; ++M) days += mdays(y,M);
  days += (uint64_t)(d-1);
  return days * DAY_SECONDS;                 // 00:00:00
}
static uint64_t ymdToEnd(int y,int m,int d){
  return ymdToStart(y,m,d) + (DAY_SECONDS - 1); // 23:59:59
}
static inline long dayIndex(uint64_t t){ return (long)(t / DAY_SECONDS); }

// ---------- LED helpers ----------
static inline void setBarRaw(int idx, bool on){
  uint8_t pin = REVERSE_BAR ? BAR[9-idx] : BAR[idx];
  if (COMMON_ANODE) digitalWrite(pin, on ? LOW : HIGH);  // CA: LOW = on
  else              digitalWrite(pin, on ? HIGH : LOW);  // CC: HIGH = on
}
static void setBar(int lit){
  lit = constrain(lit, 0, 10);
  for (int i=0;i<10;i++) setBarRaw(i, i < lit);
}

// ---------- Button (debounce) ----------
struct DebouncedButton {
  uint8_t pin; bool state=HIGH, lastStable=HIGH; unsigned long lastChange=0;
  const unsigned long DEBOUNCE_MS = 30;
  void begin(uint8_t p){ pin=p; pinMode(pin, INPUT_PULLUP);
    state=lastStable=digitalRead(pin); lastChange=millis(); }
  bool pressed(){
    bool raw = digitalRead(pin); unsigned long t=millis();
    if (raw!=state){ state=raw; lastChange=t; }
    if ((t-lastChange)>=DEBOUNCE_MS && state!=lastStable){
      lastStable=state; if (lastStable==LOW) return true;
    }
    return false;
  }
} btn;

// ---------- Buzzer (non-blocking beeps) ----------
bool beepOn=false; unsigned long nextBeepAt=0;
void runAlarmPattern(){
  unsigned long now=millis();
  if (now>=nextBeepAt){
    if (!beepOn){ tone(PIN_BUZZER, 1800); beepOn=true; nextBeepAt=now+200; }
    else         { noTone(PIN_BUZZER);     beepOn=false; nextBeepAt=now+400; }
  }
}
void stopAlarm(){ noTone(PIN_BUZZER); beepOn=false; }

// ---------- State ----------
static uint64_t startEpoch=0, dueEpoch=0;
bool alarmSilenced=false;

// even-bucket compute
void computeEvenBucket(int &lit, long &elapsed, long &total){
  long sd=dayIndex(startEpoch), dd=dayIndex(dueEpoch), nd=dayIndex(epochNow());
  total = dd - sd; if (total<1) total=1;
  elapsed = nd - sd; if (elapsed<0) elapsed=0; if (elapsed>total) elapsed=total;
  double step = (double)total / 10.0;
  lit = (step>0.0) ? (int)floor((double)elapsed / step) : 0;
  if (lit<0) lit=0; if (lit>10) lit=10;
}

bool applyDates(int yT,int mT,int dT,int yD,int mD,int dD){
  auto valid=[&](int y,int m,int d){ return (y>=2024 && y<=2100 && m>=1&&m<=12 && d>=1&&d<=mdays(y,m)); };
  if (!valid(yT,mT,dT) || !valid(yD,mD,dD)) return false;
  uint64_t s=ymdToStart(yT,mT,dT), d=ymdToEnd(yD,mD,dD);
  if (d<=s) return false;
  startEpoch=s; dueEpoch=d; baselineEpoch=startEpoch; baselineMs=millis(); alarmSilenced=false;
  return true;
}

// ---------- Serial line parser ----------
String inbuf;
bool tryParseLine(const String& line){
  int yT,mT,dT,yD,mD,dD;
  // 1) Six integers separated by spaces. Learned in C class
  if (sscanf(line.c_str(), "%d %d %d %d %d %d", &yT,&mT,&dT,&yD,&mD,&dD) == 6){
    return applyDates(yT,mT,dT, yD,mD,dD);
  }
  // 2) Two ISO dates separated by space or comma
  if (sscanf(line.c_str(), "%d-%d-%d %d-%d-%d", &yT,&mT,&dT,&yD,&mD,&dD) == 6 ||
      sscanf(line.c_str(), "%d-%d-%d,%d-%d-%d", &yT,&mT,&dT,&yD,&mD,&dD) == 6){
    return applyDates(yT,mT,dT, yD,mD,dD);
  }
  // 3) Query style: start=YYYY-MM-DD&due=YYYY-MM-DD
  if (line.indexOf("start=")>=0 && line.indexOf("due=")>=0){
    int a,b,c,d,e,f;
    if (sscanf(line.c_str(),"start=%d-%d-%d&due=%d-%d-%d",&a,&b,&c,&d,&e,&f)==6){
      return applyDates(a,b,c,d,e,f);
    }
  }
  return false;
}

void setup(){
  for (auto p: BAR){ pinMode(p, OUTPUT); digitalWrite(p, COMMON_ANODE?HIGH:LOW); }
  pinMode(PIN_BUZZER, OUTPUT);
  btn.begin(PIN_BUTTON);

  Serial.begin(115200);
  delay(200);
  Serial.println(F("\nUSB Serial Calendar Ready"));
  Serial.println(F("Send: YYYY MM DD YYYY MM DD (e.g., 2025 10 18 2025 10 23)"));

  // Default dates so you see something at boot
  applyDates(2025,10,1, 2025,10,21);

  setBar(10); delay(250); setBar(0);
}

void loop(){
  // 1) Read any serial line
  while (Serial.available()){
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n'){
      String line = inbuf; inbuf = "";
      line.trim();
      if (line.length()){
        bool ok = tryParseLine(line);
        if (ok) Serial.println(F("OK: dates applied"));
        else    Serial.println(F("ERR: bad format"));
      }
    } else {
      inbuf += c;
      if (inbuf.length() > 120) inbuf = ""; // safety
    }
  }

  // 2) Button to silence alarm
  if (btn.pressed()){ alarmSilenced = true; stopAlarm(); }

  // 3) Update LEDs & alarm
  int lit; long elapsed,total; computeEvenBucket(lit,elapsed,total);
  bool due = (elapsed >= total);

  if (!due){
    setBar(lit);
    stopAlarm();
    alarmSilenced = false;
  } else {
    setBar(10);
    bool blink = ((millis()/500U)%2)==0;
    setBarRaw(9, blink);
    if (!alarmSilenced) runAlarmPattern(); else stopAlarm();
  }

  delay(10);
}
