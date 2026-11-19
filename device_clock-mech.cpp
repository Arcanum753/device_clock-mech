#include "core_web/FSWebServerLib.h"

#include <string.h>

#include "core_json/core_json.h"

#include "device_clock-mech.h"
#include "common/common.h"
#include "device_clock-mech_version.h"
#include "core_sys/eertos.h"

#include "core_terminal/core_terminal.h"
#include "core_terminal/ErriezSerialTerminal.h"
#include "core_led/core_led.h"

#include "common/TimeLib.h"

CLASS_DEVICE_CLOCKMECH device_clock_mech;
void CLASS_DEVICE_CLOCKMECH::setFs(fs::LittleFSFS* fs)  {   _fs = fs;   }

// ============================================================
// begin()
// ============================================================
void CLASS_DEVICE_CLOCKMECH::begin() {
    //общий сброс
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    GoToTaskAfterStep = Idle_task;
    _mechControlSteps = 0;
    _timeMechMin = 0;
    _timeMechHour = 0;
    _timeMinReal = 0;
    _timeHourReal = 0;
    _Mech_Status = STATUS_IDLE;
    _minPrev = 0;
    ledClearState(LED_PRIO_DEV); // сброс моргания ошибки устройства
    GetSens();
    
    defaultConfig(); //конфиги
    if (loadConfig() == false) { saveConfig(); }

    clockMechTerminalRegister(); // терминал
    MechInitGPIOs(); // инит GPIO

    if (_config.enable_status == MODE_WORK) {SetTask(MechSet1200_Setup); } // если норм режим то работаем
    SetTask(PollTimeTask);
}

void CLASS_DEVICE_CLOCKMECH::begin(ModContext& ctx) {
#if defined(ESP32)
    _fs = ctx.fs;
#endif
    begin();
}

// ============================================================
// web_Init()
// ============================================================
void CLASS_DEVICE_CLOCKMECH::web_Init() {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);

    ESPHTTPServer.on("/clock-mech/save", HTTP_POST, [this](AsyncWebServerRequest *request) {
        if (!ESPHTTPServer.checkAuth(request)) { return request->requestAuthentication(); }
        this->handleSave(request);
    });

    ESPHTTPServer.on("/clock-mech/info", HTTP_GET, [this](AsyncWebServerRequest *request) {
        if (!ESPHTTPServer.checkAuth(request)) { return request->requestAuthentication(); }
        this->handleInfo(request);
    });

    ESPHTTPServer.on("/clock-mech/reset", HTTP_POST, [this](AsyncWebServerRequest *request) {
        if (!ESPHTTPServer.checkAuth(request)) { return request->requestAuthentication(); }
        this->handleReset(request);
    });

    ESPHTTPServer.on("/clock-mech/count", HTTP_POST, [this](AsyncWebServerRequest *request) {
        if (!ESPHTTPServer.checkAuth(request)) { return request->requestAuthentication(); }
        this->handleCount(request);
    });

    
    ESPHTTPServer.on("/clock-mech/step",   HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdStepWeb(request); else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/dir",    HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdDirWeb(request);  else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/en",     HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdEnWeb(request);   else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/sled",   HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdSledWeb(request); else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/sens",   HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdSensWeb(request); else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/n",      HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdNWeb(request);    else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/reset",  HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdResetWeb(request);  else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/set-xx00", HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdSetxx00Web(request); else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/set-12xx", HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdSet12xxWeb(request); else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/count",  HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdCountWeb(request); else request->requestAuthentication(); });
    ESPHTTPServer.on("/clock-mech/status", HTTP_GET, [](AsyncWebServerRequest *request) { if (ESPHTTPServer.checkAuth(request)) cmdStatusWeb(request); else request->requestAuthentication(); });

    ESPHTTPServer.on("/clock-mech/ver", HTTP_GET, [this](AsyncWebServerRequest *request) { this->html_ver_get(request);});
}

// ============================================================
// Веб-обработчики
// ============================================================
void CLASS_DEVICE_CLOCKMECH::handleInfo(AsyncWebServerRequest *request) {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    JsonDocument doc;
    doc["enable_status"]        = _config.enable_status;
    doc["stepsPerRevolution"]   = _config.stepsPerRevolution;
    doc["pollInterval"]         = _config.pollInterval;
    doc["errorLimitSteps"]      = _config.errorLimitSteps;
    doc["sensorLedEnabled"]     = _config.sensorLedEnabled;
    doc["status"]               = _Mech_Status;
    doc["mechMin"]              = _timeMechMin;
    doc["mechHour"]             = _timeMechHour;
    doc["mechControlSteps"]     = _mechControlSteps;

    time_t t = getCurrentTime();
    if (t > 0) {
        char buf[9];
        snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hour(t), minute(t), second(t));
        doc["currentTime"] = buf;
    } else { doc["currentTime"] = "N/A"; }
    String json;
    serializeJson(doc, json);
    request->send(200, "application/json", json);
}

void CLASS_DEVICE_CLOCKMECH::handleSave(AsyncWebServerRequest *request) {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);

    if (request->args() > 0) {
        for (uint8_t i = 0; i < request->args(); i++) {
            String name = request->argName(i);
            String val  = request->arg(i);

            if (name == "enable_status")            { _config.enable_status = (uint8_t)val.toInt(); }
            else if (name == "stepsPerRevolution")  { _config.stepsPerRevolution = (uint16_t)val.toInt(); }
            else if (name == "pollInterval")        { _config.pollInterval = (uint16_t)val.toInt(); if (_config.pollInterval < 1) _config.pollInterval = 1; }
            else if (name == "errorLimitSteps")     { _config.errorLimitSteps = (uint16_t)val.toInt(); }
            else if (name == "sensorLedEnabled")    { _config.sensorLedEnabled = (val == "true"); }
        }
        saveConfig();
        request->send(200, "text/plain", "OK");
    }
}

void CLASS_DEVICE_CLOCKMECH::handleReset(AsyncWebServerRequest *request) {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    if (_config.enable_status == MODE_WORK) { request->send(403, "application/json", "{\"error\":\"Blocked: WORK mode\"}"); return; }
    SetTask(MechSet1200_Setup);
    request->send(200, "text/plain", "OK");
}

void CLASS_DEVICE_CLOCKMECH::handleCount(AsyncWebServerRequest *request) {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    if (_config.enable_status == MODE_WORK) { request->send(403, "application/json", "{\"error\":\"Blocked: WORK mode\"}"); return; }
    SetTask(MechCountStepsSetup);
    request->send(200, "text/plain", "OK");
}

// ============================================================
// Конфиг
// ============================================================
void CLASS_DEVICE_CLOCKMECH::defaultConfig() {
    _config.enable_status      = MODE_DEBUG;
    _config.stepsPerRevolution = 0;
    _config.pollInterval       = 5;
    _config.errorLimitSteps    = 500;
    _config.sensorLedEnabled   = true;
}

bool CLASS_DEVICE_CLOCKMECH::loadConfig() {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    JsonDocument doc;
    if (core_json.jsonFileLoadDoc(CONFIG_FILE_CLOCKMECH, doc) == false) { return false; }

    _config.enable_status       = doc["enable_status"].as<uint8_t>();
    _config.stepsPerRevolution  = doc["stepsPerRevolution"].as<uint16_t>();
    _config.pollInterval        = doc["pollInterval"].as<uint16_t>();
    _config.errorLimitSteps     = doc["errorLimitSteps"].as<uint16_t>();
    _config.sensorLedEnabled    = doc["sensorLedEnabled"].as<bool>();

    if (_config.pollInterval < 1)   { _config.pollInterval = 5; }
    if (_config.stepsPerRevolution < 1) { _config.stepsPerRevolution = 400; }

    return true;
}

bool CLASS_DEVICE_CLOCKMECH::saveConfig() {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    JsonDocument doc;
    core_json.jsonFileLoadDoc(CONFIG_FILE_CLOCKMECH, doc);
    doc["enable_status"]        = _config.enable_status;
    doc["stepsPerRevolution"]   = _config.stepsPerRevolution;
    doc["pollInterval"]         = _config.pollInterval;
    doc["errorLimitSteps"]      = _config.errorLimitSteps;
    doc["sensorLedEnabled"]     = _config.sensorLedEnabled;
    return core_json.jsonFileSaveDoc(CONFIG_FILE_CLOCKMECH, doc);
}

// ============================================================
// Версионные методы
// ============================================================
String CLASS_DEVICE_CLOCKMECH::getVersionStr() { return String(DEVICE_CLOCK_MECH_VERSION);  }
String CLASS_DEVICE_CLOCKMECH::getGeneratedTime() { return String(DEVICE_CLOCK_MECH_GENERATED_TIME);    }
String CLASS_DEVICE_CLOCKMECH::getCommitDateStr() { return String(DEVICE_CLOCK_MECH_COMMIT_DATE_STR);   }

void CLASS_DEVICE_CLOCKMECH::html_ver_get(AsyncWebServerRequest *request) {
    DEBUGCLOCKMECH("%s\r\n", __FUNCTION__);
    String values = "";
    values += "clockmechversion|" + getVersionStr()    + "|div\n";
    values += "clockmechgentime|" + getGeneratedTime() + "|div\n";
    values += "clockmechgendate|" + getCommitDateStr() + "|div\n";
    request->send(200, "text/plain", values);
}

// ============================================================
// Терминальные команды
// ============================================================
static const char* const kClockCommands[] = {
    "show", "step", "dir", "en", "sled", "sens", "n", "cnt",
    "mode", "pol", "set", "save", "1200", "xx00", "12xx", nullptr
};

static const char kClockHelp[] PROGMEM =
    "clock - mechanical clock control (config is saved only by 'clock save')\r\n"
    "  clock show             status, config, sensors and pins\r\n"
    "  clock step             one step\r\n"
    "  clock dir              toggle direction\r\n"
    "  clock en               toggle driver enable\r\n"
    "  clock sled             toggle sensor LED\r\n"
    "  clock sens             read sensors\r\n"
    "  clock n <N>            make N steps\r\n"
    "  clock cnt              calibrate steps per revolution\r\n"
    "  clock mode [dbg|work]  show/toggle/set mode (not saved)\r\n"
    "  clock pol              poll time now\r\n"
    "  clock set <h> [m]      set arrows to hh:mm\r\n"
    "  clock xx00             set 00:00 by sensors\r\n"
    "  clock 12xx             set 12:xx by sensors\r\n"
    "  clock 1200             set 12:00 by sensors\r\n"
    "  clock save             persist config\r\n"
    "  clock help             this help\r\n";

static void s_clockCmd() {
    char* sub = term.getNext();
    if (sub == nullptr || strcmp(sub, "help") == 0) { TerminalPrintText(kClockHelp); return; }

    if (strcmp(sub, "show") == 0 || strcmp(sub, "stat") == 0) { CLASS_DEVICE_CLOCKMECH::cmdStatus();    return; }
    if (strcmp(sub, "step") == 0) { CLASS_DEVICE_CLOCKMECH::cmdStep();     return; }
    if (strcmp(sub, "dir")  == 0) { CLASS_DEVICE_CLOCKMECH::cmdDir();      return; }
    if (strcmp(sub, "en")   == 0) { CLASS_DEVICE_CLOCKMECH::cmdEn();       return; }
    if (strcmp(sub, "sled") == 0) { CLASS_DEVICE_CLOCKMECH::cmdSled();     return; }
    if (strcmp(sub, "sens") == 0) { CLASS_DEVICE_CLOCKMECH::cmdSens();     return; }
    if (strcmp(sub, "n")    == 0) { CLASS_DEVICE_CLOCKMECH::cmdN();        return; }
    if (strcmp(sub, "cnt")  == 0) { CLASS_DEVICE_CLOCKMECH::cmdCount();    return; }
    if (strcmp(sub, "mode") == 0) { CLASS_DEVICE_CLOCKMECH::cmdMode();     return; }
    if (strcmp(sub, "pol")  == 0) { CLASS_DEVICE_CLOCKMECH::cmdPoll();     return; }
    if (strcmp(sub, "set")  == 0) { CLASS_DEVICE_CLOCKMECH::cmdSetArrows(); return; }
    if (strcmp(sub, "save") == 0) { CLASS_DEVICE_CLOCKMECH::cmdSave();     return; }
    if (strcmp(sub, "1200") == 0) { CLASS_DEVICE_CLOCKMECH::cmdSet1200();  return; }
    if (strcmp(sub, "xx00") == 0) { CLASS_DEVICE_CLOCKMECH::cmdSetxx00();  return; }
    if (strcmp(sub, "12xx") == 0) { CLASS_DEVICE_CLOCKMECH::cmdSet12xx();  return; }

    DBG_MOD("[D_CLOCKMECH] ", "Unknown clock subcommand '%s'. Type 'clock help'.\r\n", sub);
}

void clockMechTerminalRegister() {
    TerminalRegisterModule("device_clock-mech", "clock", "mechanical clock control",
                           s_clockCmd, kClockCommands, kClockHelp, true);

    // Старые имена c-* сохранены скрытыми алиасами (слоты не занимают).
    TerminalRegisterAlias("c-step", CLASS_DEVICE_CLOCKMECH::cmdStep);
    TerminalRegisterAlias("c-dir",  CLASS_DEVICE_CLOCKMECH::cmdDir);
    TerminalRegisterAlias("c-enc",  CLASS_DEVICE_CLOCKMECH::cmdEn);
    TerminalRegisterAlias("c-sled", CLASS_DEVICE_CLOCKMECH::cmdSled);
    TerminalRegisterAlias("c-sens", CLASS_DEVICE_CLOCKMECH::cmdSens);
    TerminalRegisterAlias("c-n",    CLASS_DEVICE_CLOCKMECH::cmdN);
    TerminalRegisterAlias("c-12",   CLASS_DEVICE_CLOCKMECH::cmdSet1200);
    TerminalRegisterAlias("c-cnt",  CLASS_DEVICE_CLOCKMECH::cmdCount);
    TerminalRegisterAlias("c-mode", CLASS_DEVICE_CLOCKMECH::cmdMode);
    TerminalRegisterAlias("c-pol",  CLASS_DEVICE_CLOCKMECH::cmdPoll);
    TerminalRegisterAlias("c-stat", CLASS_DEVICE_CLOCKMECH::cmdStatus);
    TerminalRegisterAlias("c-set",  CLASS_DEVICE_CLOCKMECH::cmdSetArrows);
    TerminalRegisterAlias("c-save", CLASS_DEVICE_CLOCKMECH::cmdSave);
    TerminalRegisterAlias("c-m00",  CLASS_DEVICE_CLOCKMECH::cmdSetxx00);
    TerminalRegisterAlias("c-h12",  CLASS_DEVICE_CLOCKMECH::cmdSet12xx);
}
