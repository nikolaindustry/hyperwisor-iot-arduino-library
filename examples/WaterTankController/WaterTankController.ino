/**
 * Overhead Water Tank Controller
 *
 * Knows how full the tank is, runs the pump to fill it, and stops before the
 * pump runs dry.
 *
 * The widget IDs below are the contract with the dashboard. A value sent to
 * "tank-level" lands in the widget whose id is "tank-level"; nothing else
 * connects them, so if you rename one, rename both.
 *
 *   tank-level      gauge    0-100 %
 *   flow-rate       gauge    0-60 L/min
 *   pump-state      status   filling | full | idle | low | nosupply | dry
 *   pump            switch   sends PUMP  SET_STATE ON/OFF
 *   auto-fill       switch   sends AUTO  SET_STATE ON/OFF
 *   today-runtime   label    "14 min"
 *   last-fill       label    "Filled to 95% at 06:40, took 12 min"
 *
 * Wiring (any ESP32):
 *   HC-SR04   TRIG 5, ECHO 18   — measures the air gap above the water
 *   YF-S201   signal 19         — flow, and the only honest way to tell the
 *                                 pump is actually moving water
 *   Relay     IN 23             — the pump contactor. ACTIVE_LOW on most
 *                                 cheap relay boards; check yours.
 *
 * THE PUMP IS THE POINT. A pump told to run with no water at the inlet
 * destroys its seals in minutes. Level alone cannot tell you that — the tank
 * reads empty either way. Flow can: pump on, no flow, something is wrong.
 * That is what the dry-run lock below is for, and why it latches rather than
 * retrying: a pump that retries every minute is a pump that dies overnight.
 */

#include <hyperwisor-iot.h>

HyperwisorIOT device;

// ---- pins ------------------------------------------------------------
const int PIN_TRIG = 5, PIN_ECHO = 18, PIN_FLOW = 19, PIN_RELAY = 23;
const bool RELAY_ACTIVE_LOW = true;

// ---- the tank, in centimetres ---------------------------------------
// Measured from the sensor face. EMPTY_CM is the gap when the tank is empty,
// FULL_CM the gap when it is full. Measure yours; guessing here is why a
// gauge reads 112%.
const float EMPTY_CM = 120.0, FULL_CM = 15.0;

// ---- behaviour -------------------------------------------------------
int lowPct = 25, fullPct = 95;        // changed from the dashboard, SET_LIMITS
bool autoFill = true;
bool pumpOn = false;
bool dryLock = false;                  // latched; cleared only by RESET_LOCK

// ---- flow counting ---------------------------------------------------
// YF-S201: about 450 pulses per litre. Counted in an ISR, so volatile.
volatile unsigned long pulses = 0;
void IRAM_ATTR onPulse() { pulses++; }
const float PULSES_PER_LITRE = 450.0;

float levelPct = 0, flowLpm = 0;
unsigned long pumpStartedMs = 0, runTodayMs = 0, dryRunSinceMs = 0;
int fillStartPct = 0;
String lastFill = "--";

unsigned long lastSample = 0, lastReport = 0;

// ---------------------------------------------------------------------

void setRelay(bool on) {
  digitalWrite(PIN_RELAY, (on == !RELAY_ACTIVE_LOW) ? HIGH : LOW);
}

void stopPump(const char *why) {
  if (!pumpOn) return;
  pumpOn = false;
  setRelay(false);
  unsigned long ran = millis() - pumpStartedMs;
  runTodayMs += ran;
  dryRunSinceMs = 0;
  lastFill = String("Filled to ") + String((int)levelPct) + "% , took " +
             String(ran / 60000) + " min (from " + String(fillStartPct) + "%)";
  Serial.println(String("pump off: ") + why);
}

void startPump(const char *why) {
  if (pumpOn) return;
  if (dryLock) { Serial.println("pump refused: dry-run lock is set"); return; }
  pumpOn = true;
  fillStartPct = (int)levelPct;
  pumpStartedMs = millis();
  dryRunSinceMs = millis();
  setRelay(true);
  Serial.println(String("pump on: ") + why);
}

float readLevelPct() {
  digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(3);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  // 30 ms ceiling: about 5 m, past any domestic tank. A timeout returns 0,
  // which must not be read as "full" — hence the guard below.
  unsigned long us = pulseIn(PIN_ECHO, HIGH, 30000UL);
  if (us == 0) return levelPct;              // no echo: keep the last good read
  float cm = us / 58.0;
  float pct = (EMPTY_CM - cm) * 100.0 / (EMPTY_CM - FULL_CM);
  return constrain(pct, 0.0, 100.0);
}

const char *stateWord() {
  if (dryLock) return "dry";
  if (pumpOn)  return flowLpm < 1.0 ? "nosupply" : "filling";
  if (levelPct >= fullPct) return "full";
  if (levelPct <= lowPct)  return "low";
  return "idle";
}

void report() {
  String me = device.getDeviceId();
  device.updateWidget(me, "tank-level", levelPct);
  device.updateWidget(me, "flow-rate", flowLpm);
  device.updateWidget(me, "pump-state", String(stateWord()));
  device.updateWidget(me, "pump", String(pumpOn ? "ON" : "OFF"));
  device.updateWidget(me, "auto-fill", String(autoFill ? "ON" : "OFF"));
  unsigned long total = runTodayMs + (pumpOn ? millis() - pumpStartedMs : 0);
  device.updateWidget(me, "today-runtime", String(total / 60000) + " min");
  device.updateWidget(me, "last-fill", lastFill);
}

void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_RELAY, OUTPUT);
  setRelay(false);                                   // never boot with the pump live
  pinMode(PIN_FLOW, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_FLOW), onPulse, FALLING);

  device.setDeviceName("Water Tank");                // what the router shows
  device.setProvisioningAP("Water-Tank-" + device.macSuffix());
  device.setFirmwareVersion("1.0.0");

  device.setUserCommandHandler([](JsonObject &msg) {
    if (!msg.containsKey("payload")) return;
    JsonArray commands = msg["payload"]["commands"];
    for (JsonObject cmd : commands) {
      String name = cmd["command"].as<String>();
      for (JsonObject act : cmd["actions"].as<JsonArray>()) {
        JsonObject p = act["params"];

        if (name == "PUMP") {
          // The dashboard sends "ON"/"OFF" as a string. Comparing to a bool
          // here would silently do nothing, which reads on screen as the
          // switch working and the pump ignoring it.
          String state = p["state"].as<String>();
          if (state == "ON") { autoFill = false; startPump("asked from the dashboard"); }
          else               { autoFill = false; stopPump("asked from the dashboard"); }

        } else if (name == "AUTO") {
          autoFill = (p["state"].as<String>() == "ON");

        } else if (name == "SET_LIMITS") {
          if (p.containsKey("low"))  lowPct  = constrain(p["low"].as<int>(), 5, 90);
          if (p.containsKey("full")) fullPct = constrain(p["full"].as<int>(), 10, 100);
          if (fullPct <= lowPct) fullPct = min(100, lowPct + 10);   // never invert

        } else if (name == "RESET_LOCK") {
          dryLock = false;
          Serial.println("dry-run lock cleared by hand");
        }
      }
    }
    report();                                        // answer every command with the truth
  });

  device.begin();
  Serial.println("Water tank controller ready");
}

void loop() {
  device.loop();
  unsigned long now = millis();

  if (now - lastSample >= 1000) {
    lastSample = now;

    noInterrupts();
    unsigned long p = pulses; pulses = 0;
    interrupts();
    flowLpm = (p / PULSES_PER_LITRE) * 60.0;         // one second of pulses

    levelPct = readLevelPct();

    // Dry run: the pump has been on for 20 seconds and nothing is moving.
    // 20 s, not 5, because a pump takes a few seconds to prime and a shorter
    // window locks out a perfectly healthy pump on every start.
    if (pumpOn && flowLpm < 1.0 && now - dryRunSinceMs > 20000UL) {
      stopPump("no flow - dry run");
      dryLock = true;
    }
    if (pumpOn && flowLpm >= 1.0) dryRunSinceMs = now;   // primed; restart the window

    if (autoFill && !dryLock) {
      if (!pumpOn && levelPct <= lowPct)  startPump("level is low");
      if (pumpOn  && levelPct >= fullPct) stopPump("tank is full");
    }
  }

  if (now - lastReport >= 2000) { lastReport = now; report(); }
}
