/*
 * Mochan - ESP32-C3 Super Mini desk robot
 *
 * Hardware:
 *   OLED (I2C)   SDA -> GPIO 8, SCK/SCL -> GPIO 9, VCC -> 3.3, GND -> G
 *   TB6612FNG    AIN1 -> 4, AIN2 -> 5, PWMA -> 3
 *                BIN1 -> 6, BIN2 -> 7, PWMB -> 10
 *                VCC + STBY -> 3.3, VM -> 5V, GND -> G
 *   Motors       2 motors, one per channel:
 *                AO1/AO2 -> left motor, BO1/BO2 -> right motor
 *                (no capacitor: speeds are kept modest and ramped gently)
 *   Tilt switch  (optional) SW-520D: one leg -> GPIO 21, other leg -> G
 *
 * Usage:
 *   Connect your phone to Wi-Fi "mochan" (password below), then open http://192.168.4.1
 *
 * Changes vs. the original sample:
 *   - TB6612 pinout with real PWM speed control and soft start/stop ramps
 *     (gentle on USB power when there is no capacitor)
 *   - Random eye glances only; the robot moves only when you press a button
 *   - Hold-to-drive controls with a safety watchdog: motors stop if commands stop
 *   - Password-protected Wi-Fi access point
 *   - Supports both SH1106 (1.3") and SSD1306 (0.96") displays
 */

#include <Arduino.h>
#include <esp_system.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Wire.h>
#include <Adafruit_GFX.h>

/* ======================= CONFIG ======================= */

// Display: 1 = SH1106 (most 1.3" OLEDs), 0 = SSD1306 (most 0.96" OLEDs)
// If the screen shows noise or a shifted image, flip this value.
#define OLED_SH1106 1
#define OLED_ADDR   0x3C   // try 0x3D if the screen stays blank

// Wi-Fi access point. Password must be at least 8 characters.
const char* AP_SSID = "mochan";
const char* AP_PASS = "mochan1234";   // CHANGE THIS

// Motor speeds (0-255) for 2 motors on USB power with no capacitor.
// If the board reboots when the motors start (Serial shows "reset: BROWNOUT"),
// lower these by ~10. Raise them once you have a battery and a capacitor.
const int MAX_SPEED  = 255;   // driving straight (full power)
const int TURN_SPEED = 255;   // turning (full power)
const int RAMP_STEP  = 4;     // speed change per 10 ms tick (lower = gentler)
// Lowest duty actually sent to a running motor. Below this the motor just
// stalls (buzzes, draws current, heats the driver) instead of turning.
const int MIN_DUTY   = 110;
// Heat safety: stop if any motor runs continuously this long (ms).
const uint32_t MAX_CONTINUOUS_MS = 4000;

// If a side drives backwards when you press UP, set its flag to true
// (or swap that motor's two wires).
const bool INVERT_LEFT  = false;
const bool INVERT_RIGHT = false;

// Safety: stop if the phone stops sending drive commands for this long (ms)
const uint32_t DRIVE_TIMEOUT_MS = 400;
// Pause random behaviors for this long after manual driving (ms)
const uint32_t MANUAL_HOLD_MS = 5000;

// Optional SW-520D tilt switch on GPIO 21. Leave at 0 unless it is wired,
// otherwise the robot thinks it is always tilted.
#define USE_TILT 0
const uint8_t TILT_PIN = 21;

/* ======================= PINS ======================= */

#define OLED_SDA 8
#define OLED_SCL 9
#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1

const uint8_t PWM_FREQ_RES = 8;       // 8-bit duty: 0-255
const uint32_t PWM_FREQ    = 20000;   // 20 kHz: above hearing, no motor whine

/* ======================= DISPLAY ======================= */

#if OLED_SH1106
  #include <Adafruit_SH110X.h>
  typedef Adafruit_SH1106G OledDisplay;
#else
  #include <Adafruit_SSD1306.h>
  typedef Adafruit_SSD1306 OledDisplay;
#endif

OledDisplay display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// Include RoboEyes LAST: it defines short macros (N, E, S, W, ON, OFF, DEFAULT)
// that would break other libraries if included before them.
#include <FluxGarage_RoboEyes.h>
RoboEyes<OledDisplay> roboEyes(display);

/* ======================= MOTORS ======================= */

// Each side of the robot (left/right) is one TB6612 channel.
// Methods live inside the struct so the Arduino IDE's automatic
// prototype generator can't trip over the custom type.
struct Side {
  uint8_t in1, in2, pwmPin, channel;
  bool invert;
  int current;   // speed being output now (-255..255)
  int target;    // speed we are ramping toward

  // LEDC PWM API changed in ESP32 Arduino core 3.x; support both.
  void pwmAttach() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(pwmPin, PWM_FREQ, PWM_FREQ_RES);
#else
    ledcSetup(channel, PWM_FREQ, PWM_FREQ_RES);
    ledcAttachPin(pwmPin, channel);
#endif
  }

  void pwmWrite(uint32_t duty) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(pwmPin, duty);
#else
    ledcWrite(channel, duty);
#endif
  }

  void apply() {
    int v = invert ? -current : current;
    if (v > 0)      { digitalWrite(in1, HIGH); digitalWrite(in2, LOW);  }
    else if (v < 0) { digitalWrite(in1, LOW);  digitalWrite(in2, HIGH); }
    else            { digitalWrite(in1, LOW);  digitalWrite(in2, LOW);  }  // coast
    pwmWrite(v == 0 ? 0 : max(abs(v), MIN_DUTY));
  }

  void begin() {
    pinMode(in1, OUTPUT);
    pinMode(in2, OUTPUT);
    pwmAttach();
    current = 0;
    target = 0;
    apply();
  }

  // Ramp toward the target a little at a time. Reversing passes through zero,
  // so there are no hard direction flips that spike the current.
  void ramp() {
    if (current < target)      current = min(current + RAMP_STEP, target);
    else if (current > target) current = max(current - RAMP_STEP, target);
    apply();
  }
};

Side leftSide  = {4, 5, 3,  0, INVERT_LEFT,  0, 0};
Side rightSide = {6, 7, 10, 1, INVERT_RIGHT, 0, 0};

void setDrive(int left, int right) {
  leftSide.target  = constrain(left,  -255, 255);
  rightSide.target = constrain(right, -255, 255);
}

void stopMotors() { setDrive(0, 0); }

void updateMotors() {
  static uint32_t lastRamp = 0;
  static uint32_t runningSince = 0;
  uint32_t now = millis();

  // Heat safety: never run a motor nonstop for too long
  bool running = leftSide.target != 0 || rightSide.target != 0;
  if (!running) {
    runningSince = now;
  } else if (now - runningSince > MAX_CONTINUOUS_MS) {
    Serial.println("safety: motors ran too long, stopping");
    stopMotors();
    runningSince = now;
  }

  if (now - lastRamp >= 10) {
    lastRamp = now;
    leftSide.ramp();
    rightSide.ramp();
  }
}

/* ======================= STATE ======================= */

enum BehaviorMode { MODE_SLEEP, MODE_WIGGLE, MODE_CURIOUS };
BehaviorMode behaviorMode = MODE_CURIOUS;

bool manualDriving = false;
uint32_t lastManualCmd = 0;
bool tilted = false;

/* ======================= EYES ======================= */

void applyModeEyes() {
  if (tilted) return;
  switch (behaviorMode) {
    case MODE_SLEEP:
      roboEyes.setIdleMode(OFF, 0, 0);
      roboEyes.setMood(TIRED);
      roboEyes.setPosition(DEFAULT);
      roboEyes.setCuriosity(OFF);
      break;
    case MODE_WIGGLE:
      roboEyes.setIdleMode(ON, 2, 2);
      roboEyes.setMood(HAPPY);
      roboEyes.setCuriosity(OFF);
      break;
    case MODE_CURIOUS:
      roboEyes.setIdleMode(ON, 2, 2);
      roboEyes.setMood(DEFAULT);
      roboEyes.setCuriosity(ON);
      break;
  }
}

/* ======================= RANDOM BEHAVIORS ======================= */
// Eyes only: the motors never move on their own, only from the app buttons.
// Non-blocking: picks a random glance, holds it, pauses, repeats.

bool actionRunning = false;
uint32_t actionEndsAt = 0;
uint32_t nextActionAt = 0;

void startRandomAction() {
  switch (random(6)) {
    case 0: roboEyes.setPosition(DEFAULT); break;
    case 1: roboEyes.setPosition(S);       break;
    case 2: roboEyes.setPosition(W);       break;
    case 3: roboEyes.setPosition(E);       break;
    case 4: roboEyes.setPosition(NW);      break;
    default: roboEyes.setPosition(NE);     break;
  }

  uint32_t dur = (behaviorMode == MODE_WIGGLE) ? random(300, 800)    // quick glances
                                               : random(800, 2000);  // longer looks

  actionRunning = true;
  actionEndsAt = millis() + dur;
}

void updateBehavior() {
  uint32_t now = millis();

  // Manual driving watchdog
  if (manualDriving && (int32_t)(now - lastManualCmd) > (int32_t)DRIVE_TIMEOUT_MS) {
    manualDriving = false;
    stopMotors();
  }

  if (tilted || manualDriving || behaviorMode == MODE_SLEEP) return;
  if ((int32_t)(now - lastManualCmd) < (int32_t)MANUAL_HOLD_MS) return;

  if (actionRunning) {
    if ((int32_t)(now - actionEndsAt) >= 0) {
      actionRunning = false;
      uint32_t pause = (behaviorMode == MODE_WIGGLE) ? random(1500, 5000)
                                                     : random(3000, 9000);
      nextActionAt = now + pause;
      if (random(4) == 0) roboEyes.anim_laugh();
    }
  } else if ((int32_t)(now - nextActionAt) >= 0) {
    startRandomAction();
  }
}

/* ======================= TILT SWITCH ======================= */

void updateTilt() {
#if USE_TILT
  static bool lastRaw = false;
  static uint32_t changedAt = 0;
  bool raw = digitalRead(TILT_PIN) == HIGH;   // HIGH = ball rolled away = tilted

  if (raw != lastRaw) { lastRaw = raw; changedAt = millis(); }
  if (raw != tilted && millis() - changedAt > 150) {   // debounce
    tilted = raw;
    if (tilted) {
      manualDriving = false;
      actionRunning = false;
      stopMotors();
      roboEyes.setIdleMode(OFF, 0, 0);
      roboEyes.setMood(ANGRY);
      roboEyes.anim_confused();
    } else {
      nextActionAt = millis() + 2000;
      applyModeEyes();
    }
  }
#endif
}

/* ======================= WEB ======================= */

WebServer server(80);
DNSServer dnsServer;

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width, initial-scale=1, user-scalable=no">
<title>Mochan</title>
<style>
body{margin:0;min-height:100vh;background:radial-gradient(circle at top,#1b1b1b,#000);color:#e8e8e8;
font-family:system-ui,Arial;display:flex;align-items:center;justify-content:center;
-webkit-user-select:none;user-select:none;touch-action:none}
.panel{width:280px;padding:20px;border-radius:18px;background:rgba(255,255,255,.04);border:1px solid #333}
h2{text-align:center;margin:0 0 4px;letter-spacing:3px}
.hint{text-align:center;font-size:12px;opacity:.6;margin-bottom:14px}
.grid{display:grid;grid-template-columns:repeat(3,1fr);grid-template-rows:repeat(3,70px);gap:10px}
button{border:none;border-radius:14px;font-size:16px;font-weight:600;color:#111;background:#9FE1CB}
button:active,button.on{filter:brightness(1.25)}
.stop{background:#E24B4A;color:#fff}
.mode{margin-top:14px;display:flex;gap:6px}
.mode button{flex:1;height:44px;font-size:13px;background:#333;color:#ccc}
.mode button.active{background:#5DCAA5;color:#111}
</style></head><body>
<div class="panel">
<h2>MOCHAN</h2>
<div class="hint">Hold a button to drive</div>
<div class="grid">
 <div></div><button data-d="f">UP</button><div></div>
 <button data-d="l">LEFT</button><button class="stop" id="stop">STOP</button><button data-d="r">RIGHT</button>
 <div></div><button data-d="b">DOWN</button><div></div>
</div>
<div class="mode">
 <button data-m="sleep">SLEEP</button>
 <button data-m="wiggle">WIGGLE</button>
 <button data-m="curious" class="active">CURIOUS</button>
</div>
</div>
<script>
let timer=null,cur='s',startedAt=0,stopT=null;
const MIN_PULSE=600; // a quick tap still drives this long (ms)
const send=d=>fetch('/drive?d='+d).catch(()=>{});
function start(d){clearTimeout(stopT);cur=d;startedAt=Date.now();send(d);clearInterval(timer);timer=setInterval(()=>send(cur),150);}
function halt(){clearTimeout(stopT);if(timer){clearInterval(timer);timer=null;}send('s');}
function stop(){clearTimeout(stopT);stopT=setTimeout(halt,Math.max(0,MIN_PULSE-(Date.now()-startedAt)));}
document.querySelectorAll('[data-d]').forEach(b=>{
 b.addEventListener('pointerdown',e=>{e.preventDefault();b.setPointerCapture(e.pointerId);b.classList.add('on');start(b.dataset.d);});
 ['pointerup','pointercancel'].forEach(ev=>b.addEventListener(ev,()=>{b.classList.remove('on');stop();}));
});
document.getElementById('stop').addEventListener('pointerdown',halt);
document.querySelectorAll('[data-m]').forEach(b=>b.addEventListener('click',()=>{
 fetch('/mode?m='+b.dataset.m);
 document.querySelectorAll('[data-m]').forEach(x=>x.classList.remove('active'));
 b.classList.add('active');
}));
document.addEventListener('contextmenu',e=>e.preventDefault());
window.addEventListener('blur',halt);
document.addEventListener('visibilitychange',()=>{if(document.hidden)halt();});
</script></body></html>
)rawliteral";

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

// Shared by the web page and the Serial Monitor. Returns false for unknown commands.
bool driveCommand(char c) {
  if (tilted) { stopMotors(); return true; }

  lastManualCmd = millis();
  actionRunning = false;

  switch (c) {
    case 'f': setDrive( MAX_SPEED,  MAX_SPEED);   manualDriving = true; break;
    case 'b': setDrive(-MAX_SPEED, -MAX_SPEED);   manualDriving = true; break;
    case 'l': setDrive(-TURN_SPEED, TURN_SPEED);  manualDriving = true; break;
    case 'r': setDrive( TURN_SPEED,-TURN_SPEED);  manualDriving = true; break;
    case 's': stopMotors();                       manualDriving = false; break;
    default:  return false;
  }
  return true;
}

void handleDrive() {
  String d = server.arg("d");
  if (d.length() != 1) { server.send(400, "text/plain", "bad command"); return; }
  if (tilted) { stopMotors(); server.send(409, "text/plain", "tilted"); return; }

  // Log only when the command changes (the page repeats it every 150 ms)
  static char lastLogged = 0;
  if (d[0] != lastLogged) {
    lastLogged = d[0];
    Serial.print("drive ");
    Serial.println(d[0]);
  }

  if (!driveCommand(d[0])) { server.send(400, "text/plain", "bad command"); return; }
  server.send(204);
}

void handleMode() {
  String m = server.arg("m");
  if      (m == "sleep")   behaviorMode = MODE_SLEEP;
  else if (m == "wiggle")  behaviorMode = MODE_WIGGLE;
  else if (m == "curious") behaviorMode = MODE_CURIOUS;
  else { server.send(400, "text/plain", "bad mode"); return; }

  actionRunning = false;
  stopMotors();
  nextActionAt = millis() + 1500;
  applyModeEyes();
  server.send(204);
}

void handleNotFound() {
  // Captive portal: send any unknown URL to the control page
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(302, "text/plain", "");
}

void setupServer() {
  server.on("/", handleRoot);
  server.on("/drive", handleDrive);
  server.on("/mode", handleMode);
  server.onNotFound(handleNotFound);
  server.begin();
}

/* ======================= SETUP / LOOP ======================= */

void setup() {
  Serial.begin(115200);
  // Native USB reconnects after every reset, so give the Serial Monitor
  // up to 3 s to attach before printing boot messages.
  uint32_t serialWait = millis();
  while (!Serial && millis() - serialWait < 3000) delay(10);
  delay(200);
  Serial.println("\nMochan booting...");

  // Why did we (re)start? BROWNOUT = motors pulled the USB power too low.
  esp_reset_reason_t why = esp_reset_reason();
  Serial.print("reset: ");
  Serial.println(why == ESP_RST_BROWNOUT ? "BROWNOUT (lower MAX_SPEED or add a capacitor)"
               : why == ESP_RST_POWERON  ? "power on"
               : why == ESP_RST_SW       ? "software"
               : why == ESP_RST_PANIC    ? "crash"
               : "other");

  // Motors first, so they are guaranteed off during boot
  leftSide.begin();
  rightSide.begin();

#if USE_TILT
  pinMode(TILT_PIN, INPUT_PULLUP);
#endif

  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(400000);   // faster I2C = smoother eyes

#if OLED_SH1106
  bool ok = display.begin(OLED_ADDR, true);
#else
  bool ok = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
#endif
  if (!ok) Serial.println("OLED not found - check wiring, address, and OLED_SH1106 setting");

  roboEyes.begin(SCREEN_WIDTH, SCREEN_HEIGHT, 50);
  roboEyes.setAutoblinker(ON, 3, 2);
  applyModeEyes();

  randomSeed(esp_random());
  nextActionAt = millis() + 3000;

  WiFi.mode(WIFI_AP);
  bool apOk = WiFi.softAP(AP_SSID, AP_PASS, 6);   // channel 6: visible to every phone
  Serial.println(apOk ? "Access point started" : "Access point FAILED to start");
  // Many ESP32-C3 Super Mini boards brown out and reset in a loop at full
  // Wi-Fi power. 8.5 dBm is plenty for a phone a few meters away.
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  dnsServer.start(53, "*", WiFi.softAPIP());
  setupServer();

  Serial.print("Wi-Fi: ");
  Serial.print(AP_SSID);
  Serial.print("  ->  http://");
  Serial.println(WiFi.softAPIP());
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();
  updateTilt();
  updateBehavior();
  updateMotors();
  roboEyes.update();
}