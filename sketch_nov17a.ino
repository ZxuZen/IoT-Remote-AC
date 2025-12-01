#include <FS.h>
#include <SPIFFS.h>
#include <ArduinoJson.h>
#include <WiFi.h>              
#include <WebServer.h>         
#include <DNSServer.h>
#include <WiFiManager.h>
#include <PubSubClient.h>
#include <DYIRDaikin.h> 

char charServerMQTT[40] = "broker.hivemq.com"; 
char charPortMQTT[6] = "1883";
char charUsernameMQTT[35] = "";                
char charPasswordMQTT[33] = "";                 
char charTopicPrefixMQTT[35] = "ac/daikin";     

bool ARCRemote = true;     
bool useButton = false;    
bool useWifiLed = false;
bool useStateLed = false;
bool debug = false;

#define button_config 5   
#define pin_led_Wifi 16   
#define pin_led_IR 17     
#define pin_led_State 2   

const char *ssid_apmode = "DaikinAC";

WiFiClient espClient;
PubSubClient client(espClient);
DYIRDaikin daikinController;

bool shouldSaveConfig = false;
bool initialConfig = false;

void saveConfigCallback() {
  shouldSaveConfig = true;
}

void callbackARC(char *topic, byte *payload, unsigned int length);
void callbackBRC(char *topic, byte *payload, unsigned int length);

void publishMQTTMessage(char *topic, const char *payload, bool retain = false) {
  client.publish(topic, (uint8_t *)payload, strlen(payload), retain);
}

void publishMQTTMessage(char *topic, bool payload, bool retain = false) {
  publishMQTTMessage(topic, payload ? "true" : "false", retain);
}

void publishMQTTMessage(char *topic, int payload, bool retain = false) {
  char buf[10];
  itoa(payload, buf, 10);
  publishMQTTMessage(topic, buf, retain);
}

void publishMQTTMessage(char *topic, String payload, bool retain = false) {
  publishMQTTMessage(topic, payload.c_str(), retain);
}

void subscribeToTopic(const char *suffix) {
  char fullTopic[64];
  snprintf(fullTopic, sizeof(fullTopic), "%s/%s", charTopicPrefixMQTT, suffix);
  client.subscribe(fullTopic);
  Serial.print("Subscribed to: ");
  Serial.println(fullTopic);
}

void reconnect() {
  if (client.connected() || WiFi.status() != WL_CONNECTED) return;

  Serial.println("Connecting to MQTT...");
  uint64_t chipId = ESP.getEfuseMac();
  uint32_t shortId = (uint32_t)(chipId & 0xFFFFFFFF);
  char clientId[32];
  snprintf(clientId, sizeof(clientId), "ESP32-%08X", shortId);

  client.setServer(charServerMQTT, atoi(charPortMQTT));

  if (client.connect(clientId, charUsernameMQTT, charPasswordMQTT)) {
    Serial.println("MQTT connected");
    subscribeToTopic("Power");
    subscribeToTopic("Mode");
    subscribeToTopic("Temperature");
    subscribeToTopic("FanSpeed");
    subscribeToTopic("Swing");
  } else {
    Serial.print("MQTT failed, rc=");
    Serial.println(client.state());
  }
}

void callbackARC(char *topic, byte *payload, unsigned int length) {
  payload[length] = '\0';
  String fullTopic = String(topic);
  String actualTopic = fullTopic.substring(strlen(charTopicPrefixMQTT) + 1);
  String actualPayload = String((char *)payload);

  Serial.print("MQTT ["); Serial.print(actualTopic); Serial.print("] = "); Serial.println(actualPayload);

  if (actualTopic == "Power") {
    if (actualPayload == "true") {
      daikinController.on();
      if (useStateLed) digitalWrite(pin_led_State, HIGH);
    } else if (actualPayload == "false") {
      daikinController.off();
      if (useStateLed) digitalWrite(pin_led_State, LOW);
    }
  }

  else if (actualTopic == "Mode") {
    daikinController.on();
    if (actualPayload == "FAN") daikinController.setMode(0);
    else if (actualPayload == "COOL") daikinController.setMode(1);
    else if (actualPayload == "DRY") daikinController.setMode(2);
    else if (actualPayload == "HEAT") daikinController.setMode(3);
    if (useStateLed) digitalWrite(pin_led_State, HIGH);
  }

  else if (actualTopic == "Temperature") {
    int temp = actualPayload.toInt();
    if (temp >= 18 && temp <= 32) daikinController.setTemp(temp);
  }

  else if (actualTopic == "FanSpeed") {
    int fan = actualPayload.toInt();
    if (fan == 100) daikinController.setFan(5);       
    else if (fan >= 75) daikinController.setFan(4);   
    else if (fan >= 50) daikinController.setFan(3);   
    else if (fan >= 25) daikinController.setFan(2);   
    else daikinController.setFan(1);                  
  }

  else if (actualTopic == "Swing") {
    if (actualPayload == "ENABLED") daikinController.setSwing_on();
    else if (actualPayload == "DISABLED") daikinController.setSwing_off();
  }

  daikinController.sendCommand();
}

void callbackBRC(char *topic, byte *payload, unsigned int length) {
  callbackARC(topic, payload, length); 
}

void createWifi() {
  WiFiManagerParameter custom_text("<p><strong>MQTT Configuration</strong></p>");
  WiFiManagerParameter custom_server_MQTT("charServerMQTT", "MQTT Server", charServerMQTT, 40);
  WiFiManagerParameter custom_port_MQTT("charPortMQTT", "MQTT Port", charPortMQTT, 6);
  WiFiManagerParameter custom_topic_prefix_MQTT("charTopicPrefixMQTT", "Topic Prefix", charTopicPrefixMQTT, 36);
  WiFiManagerParameter custom_username_MQTT("charUsernameMQTT", "Username (kosongkan)", charUsernameMQTT, 35);
  WiFiManagerParameter custom_password_MQTT("charPasswordMQTT", "Password (kosongkan)", charPasswordMQTT, 33);

  WiFiManager wifiManager;
  wifiManager.setSaveConfigCallback(saveConfigCallback);
  wifiManager.addParameter(&custom_text);
  wifiManager.addParameter(&custom_server_MQTT);
  wifiManager.addParameter(&custom_port_MQTT);
  wifiManager.addParameter(&custom_topic_prefix_MQTT);
  wifiManager.addParameter(&custom_username_MQTT);
  wifiManager.addParameter(&custom_password_MQTT);
  

uint64_t chipId = ESP.getEfuseMac();
uint32_t shortId = (uint32_t)(chipId & 0xFFFFFFFF);
String ssid = String(ssid_apmode) + "-" + String(shortId, HEX);

wifiManager.setConfigPortalTimeout(300);

if (!wifiManager.startConfigPortal(ssid.c_str())) {
  Serial.println("WiFi timeout");
  delay(3000);
  ESP.restart();
}

  strcpy(charServerMQTT, custom_server_MQTT.getValue());
  strcpy(charPortMQTT, custom_port_MQTT.getValue());
  strcpy(charTopicPrefixMQTT, custom_topic_prefix_MQTT.getValue());
  strcpy(charUsernameMQTT, custom_username_MQTT.getValue());
  strcpy(charPasswordMQTT, custom_password_MQTT.getValue());

  if (shouldSaveConfig) {
    Serial.println("Saving config to SPIFFS...");
    DynamicJsonDocument json(1024);
    json["charServerMQTT"] = charServerMQTT;
    json["charPortMQTT"] = charPortMQTT;
    json["charUsernameMQTT"] = charUsernameMQTT;
    json["charPasswordMQTT"] = charPasswordMQTT;
    json["charTopicPrefixMQTT"] = charTopicPrefixMQTT;

    File configFile = SPIFFS.open("/config.json", "w");
    if (configFile) {
      serializeJson(json, configFile);
      configFile.close();
      Serial.println("Config saved.");
    } else {
      Serial.println("Failed to open config for writing");
    }
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("\nStarting Daikin AC Controller...");

  daikinController.begin(pin_led_IR); 

  if (useButton) pinMode(button_config, INPUT_PULLUP);
  if (useWifiLed) pinMode(pin_led_Wifi, OUTPUT);
  if (useStateLed) pinMode(pin_led_State, OUTPUT);

  if (!SPIFFS.begin(true)) {
    Serial.println("SPIFFS Mount Failed!");
    return;
  }

  if (SPIFFS.exists("/config.json")) {
    File configFile = SPIFFS.open("/config.json", "r");
    if (configFile) {
      size_t size = configFile.size();
      std::unique_ptr<char[]> buf(new char[size + 1]);
      configFile.readBytes(buf.get(), size);
      buf[size] = '\0';

      DynamicJsonDocument json(1024);
      auto error = deserializeJson(json, buf.get());
      if (!error) {
        if (json.containsKey("charServerMQTT")) strcpy(charServerMQTT, json["charServerMQTT"]);
        if (json.containsKey("charPortMQTT")) strcpy(charPortMQTT, json["charPortMQTT"]);
        if (json.containsKey("charUsernameMQTT")) strcpy(charUsernameMQTT, json["charUsernameMQTT"]);
        if (json.containsKey("charPasswordMQTT")) strcpy(charPasswordMQTT, json["charPasswordMQTT"]);
        if (json.containsKey("charTopicPrefixMQTT")) strcpy(charTopicPrefixMQTT, json["charTopicPrefixMQTT"]);
      }
      configFile.close();
    }
  }

  WiFi.mode(WIFI_STA);
  if (WiFi.SSID() == "") {
    initialConfig = true;
  }

  ARCRemote ? client.setCallback(callbackARC) : client.setCallback(callbackBRC);
}

void loop() {
  if (initialConfig) {
    Serial.println("No WiFi config – opening AP...");
    createWifi();
    initialConfig = false;
    delay(2000);
  }

  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    delay(1000);
  }

  if (!client.connected()) {
    reconnect();
    delay(2000);
  } else {
    client.loop();
  }

  if (useWifiLed) {
    digitalWrite(pin_led_Wifi, (WiFi.status() == WL_CONNECTED) ? LOW : HIGH);
  }

  if (useButton && digitalRead(button_config) == HIGH) {
    WiFi.disconnect(true);
    SPIFFS.remove("/config.json");
    ESP.restart();
  }
}