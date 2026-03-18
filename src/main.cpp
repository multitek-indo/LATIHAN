#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiManager.h>

namespace {
constexpr uint32_t SERIAL_BAUD = 115200;
constexpr uint32_t MQTT_RECONNECT_INTERVAL_MS = 5000;
constexpr size_t MQTT_BUFFER_SIZE = 1024;
constexpr char WIFI_AP_PASSWORD[] = "12345678";
constexpr char NVS_NAMESPACE[] = "appcfg";
constexpr char DEFAULT_MQTT_HOST[] = "broker.hivemq.com";
constexpr uint16_t DEFAULT_MQTT_PORT = 1883;

Preferences preferences;
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
WiFiManager wifiManager;

struct AppConfig {
  String mqttHost;
  uint16_t mqttPort;
  String mqttUser;
  String mqttPassword;
  String configTopic;
  String publishTopic;
  String subscribeTopic;
} config;

String deviceId;
unsigned long lastMqttReconnectAttempt = 0;
bool shouldSaveConfig = false;

String makeDefaultTopic(const String &suffix) {
  return "esp32/" + deviceId + "/" + suffix;
}

void applyDefaultConfig() {
  if (config.mqttHost.isEmpty()) {
    config.mqttHost = DEFAULT_MQTT_HOST;
  }
  if (config.mqttPort == 0) {
    config.mqttPort = DEFAULT_MQTT_PORT;
  }
  if (config.configTopic.isEmpty()) {
    config.configTopic = makeDefaultTopic("config");
  }
  if (config.publishTopic.isEmpty()) {
    config.publishTopic = makeDefaultTopic("telemetry");
  }
  if (config.subscribeTopic.isEmpty()) {
    config.subscribeTopic = makeDefaultTopic("command");
  }
}

void loadConfig() {
  preferences.begin(NVS_NAMESPACE, true);
  config.mqttHost = preferences.getString("mqtt_host", DEFAULT_MQTT_HOST);
  config.mqttPort = preferences.getUShort("mqtt_port", DEFAULT_MQTT_PORT);
  config.mqttUser = preferences.getString("mqtt_user", "");
  config.mqttPassword = preferences.getString("mqtt_pass", "");
  config.configTopic = preferences.getString("cfg_topic", "");
  config.publishTopic = preferences.getString("pub_topic", "");
  config.subscribeTopic = preferences.getString("sub_topic", "");
  preferences.end();

  applyDefaultConfig();
}

void saveConfig() {
  preferences.begin(NVS_NAMESPACE, false);
  preferences.putString("mqtt_host", config.mqttHost);
  preferences.putUShort("mqtt_port", config.mqttPort);
  preferences.putString("mqtt_user", config.mqttUser);
  preferences.putString("mqtt_pass", config.mqttPassword);
  preferences.putString("cfg_topic", config.configTopic);
  preferences.putString("pub_topic", config.publishTopic);
  preferences.putString("sub_topic", config.subscribeTopic);
  preferences.end();
  shouldSaveConfig = false;
}

void publishStatus(const char *eventName, const String &message) {
  if (!mqttClient.connected() || config.publishTopic.isEmpty()) {
    return;
  }

  StaticJsonDocument<256> doc;
  doc["device_id"] = deviceId;
  doc["event"] = eventName;
  doc["message"] = message;
  doc["ip"] = WiFi.localIP().toString();

  char buffer[256];
  const size_t written = serializeJson(doc, buffer, sizeof(buffer));
  mqttClient.publish(config.publishTopic.c_str(), buffer, written, true);
}

bool updateTopicsFromJson(const String &payload) {
  StaticJsonDocument<512> doc;
  const DeserializationError err = deserializeJson(doc, payload);
  if (err) {
    Serial.printf("Payload config tidak valid: %s\n", err.c_str());
    return false;
  }

  const String oldConfigTopic = config.configTopic;
  const String oldSubscribeTopic = config.subscribeTopic;
  bool changed = false;

  if (doc["mqtt_host"].is<const char *>()) {
    const String newValue = doc["mqtt_host"].as<String>();
    if (!newValue.isEmpty() && newValue != config.mqttHost) {
      config.mqttHost = newValue;
      changed = true;
    }
  }

  if (doc["mqtt_port"].is<uint16_t>()) {
    const uint16_t newPort = doc["mqtt_port"].as<uint16_t>();
    if (newPort > 0 && newPort != config.mqttPort) {
      config.mqttPort = newPort;
      changed = true;
    }
  }

  if (doc["mqtt_user"].is<const char *>()) {
    const String newValue = doc["mqtt_user"].as<String>();
    if (newValue != config.mqttUser) {
      config.mqttUser = newValue;
      changed = true;
    }
  }

  if (doc["mqtt_password"].is<const char *>()) {
    const String newValue = doc["mqtt_password"].as<String>();
    if (newValue != config.mqttPassword) {
      config.mqttPassword = newValue;
      changed = true;
    }
  }

  if (doc["config_topic"].is<const char *>()) {
    const String newValue = doc["config_topic"].as<String>();
    if (!newValue.isEmpty() && newValue != config.configTopic) {
      config.configTopic = newValue;
      changed = true;
    }
  }

  if (doc["publish_topic"].is<const char *>()) {
    const String newValue = doc["publish_topic"].as<String>();
    if (!newValue.isEmpty() && newValue != config.publishTopic) {
      config.publishTopic = newValue;
      changed = true;
    }
  }

  if (doc["subscribe_topic"].is<const char *>()) {
    const String newValue = doc["subscribe_topic"].as<String>();
    if (!newValue.isEmpty() && newValue != config.subscribeTopic) {
      config.subscribeTopic = newValue;
      changed = true;
    }
  }

  if (changed) {
    saveConfig();
    mqttClient.setServer(config.mqttHost.c_str(), config.mqttPort);

    if (mqttClient.connected()) {
      if (oldConfigTopic != config.configTopic && !oldConfigTopic.isEmpty()) {
        mqttClient.unsubscribe(oldConfigTopic.c_str());
      }
      if (oldSubscribeTopic != config.subscribeTopic && !oldSubscribeTopic.isEmpty()) {
        mqttClient.unsubscribe(oldSubscribeTopic.c_str());
      }
      if (!config.subscribeTopic.isEmpty()) {
        mqttClient.subscribe(config.subscribeTopic.c_str(), 1);
      }
      if (!config.configTopic.isEmpty()) {
        mqttClient.subscribe(config.configTopic.c_str(), 1);
      }
    }

    publishStatus("config_updated", "Topik MQTT berhasil diperbarui dan disimpan.");
  }

  return changed;
}

void mqttCallback(char *topic, byte *payload, unsigned int length) {
  String message;
  message.reserve(length);
  for (unsigned int i = 0; i < length; i++) {
    message += static_cast<char>(payload[i]);
  }

  const String topicString(topic);
  Serial.printf("Pesan MQTT [%s]: %s\n", topic, message.c_str());

  if (topicString == config.configTopic) {
    updateTopicsFromJson(message);
    return;
  }

  if (topicString == config.subscribeTopic) {
    if (message.equalsIgnoreCase("ping")) {
      publishStatus("pong", "ESP32 menerima perintah ping.");
      return;
    }

    StaticJsonDocument<256> doc;
    const DeserializationError err = deserializeJson(doc, message);
    if (!err && doc["command"].is<const char *>()) {
      const String command = doc["command"].as<String>();
      if (command.equalsIgnoreCase("restart")) {
        publishStatus("restarting", "ESP32 akan restart sesuai perintah MQTT.");
        delay(500);
        ESP.restart();
      }
    }
  }
}

void populateCharBuffer(char *buffer, size_t size, const String &value) {
  value.toCharArray(buffer, size);
  buffer[size - 1] = '\0';
}

void configureWifiManager() {
  static char mqttHost[64];
  static char mqttPort[8];
  static char mqttUser[64];
  static char mqttPassword[64];
  static char configTopic[128];

  populateCharBuffer(mqttHost, sizeof(mqttHost), config.mqttHost);
  snprintf(mqttPort, sizeof(mqttPort), "%u", config.mqttPort);
  populateCharBuffer(mqttUser, sizeof(mqttUser), config.mqttUser);
  populateCharBuffer(mqttPassword, sizeof(mqttPassword), config.mqttPassword);
  populateCharBuffer(configTopic, sizeof(configTopic), config.configTopic);

  WiFiManagerParameter paramMqttHost("mqtt_host", "MQTT Host", mqttHost, sizeof(mqttHost));
  WiFiManagerParameter paramMqttPort("mqtt_port", "MQTT Port", mqttPort, sizeof(mqttPort));
  WiFiManagerParameter paramMqttUser("mqtt_user", "MQTT User", mqttUser, sizeof(mqttUser));
  WiFiManagerParameter paramMqttPassword("mqtt_password", "MQTT Password", mqttPassword, sizeof(mqttPassword), "type='password'");
  WiFiManagerParameter paramConfigTopic("config_topic", "Config Topic", configTopic, sizeof(configTopic));

  wifiManager.setSaveConfigCallback([]() {
    shouldSaveConfig = true;
  });

  wifiManager.addParameter(&paramMqttHost);
  wifiManager.addParameter(&paramMqttPort);
  wifiManager.addParameter(&paramMqttUser);
  wifiManager.addParameter(&paramMqttPassword);
  wifiManager.addParameter(&paramConfigTopic);
  wifiManager.setConfigPortalTimeout(180);
  wifiManager.setConnectRetries(10);
  wifiManager.setConnectTimeout(20);

  const String apName = "ESP32-Setup-" + deviceId;
  if (!wifiManager.autoConnect(apName.c_str(), WIFI_AP_PASSWORD)) {
    Serial.println("Gagal tersambung ke WiFi. ESP restart...");
    delay(2000);
    ESP.restart();
  }

  config.mqttHost = String(paramMqttHost.getValue());
  config.mqttPort = static_cast<uint16_t>(String(paramMqttPort.getValue()).toInt());
  config.mqttUser = String(paramMqttUser.getValue());
  config.mqttPassword = String(paramMqttPassword.getValue());
  config.configTopic = String(paramConfigTopic.getValue());
  applyDefaultConfig();

  if (shouldSaveConfig) {
    saveConfig();
  }
}

bool connectMqtt() {
  mqttClient.setServer(config.mqttHost.c_str(), config.mqttPort);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setBufferSize(MQTT_BUFFER_SIZE);

  const String clientId = "esp32-" + deviceId;
  bool connected = false;

  if (config.mqttUser.isEmpty()) {
    connected = mqttClient.connect(clientId.c_str());
  } else {
    connected = mqttClient.connect(clientId.c_str(), config.mqttUser.c_str(), config.mqttPassword.c_str());
  }

  if (!connected) {
    Serial.printf("MQTT connect gagal, rc=%d\n", mqttClient.state());
    return false;
  }

  if (!config.configTopic.isEmpty()) {
    mqttClient.subscribe(config.configTopic.c_str(), 1);
  }
  if (!config.subscribeTopic.isEmpty()) {
    mqttClient.subscribe(config.subscribeTopic.c_str(), 1);
  }

  publishStatus("online", "ESP32 tersambung ke MQTT.");
  return true;
}
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(500);

  deviceId = String(static_cast<uint32_t>(ESP.getEfuseMac()), HEX);
  deviceId.toUpperCase();

  loadConfig();
  configureWifiManager();

  Serial.println();
  Serial.println("WiFi terhubung");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());
  Serial.print("MQTT Config Topic: ");
  Serial.println(config.configTopic);
  Serial.print("MQTT Subscribe Topic: ");
  Serial.println(config.subscribeTopic);
  Serial.print("MQTT Publish Topic: ");
  Serial.println(config.publishTopic);
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (!mqttClient.connected()) {
    const unsigned long now = millis();
    if (now - lastMqttReconnectAttempt >= MQTT_RECONNECT_INTERVAL_MS) {
      lastMqttReconnectAttempt = now;
      connectMqtt();
    }
    return;
  }

  mqttClient.loop();
}
