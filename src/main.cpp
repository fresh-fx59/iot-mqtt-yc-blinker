#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include <secret.h>
#include <ota.h>

// Device configuration
const char* VERSION = "blinker_1.0.0";
const char* DEVICE_TYPE = "smart_blinker";

// MQTT Configuration
const char* MQTT_SERVER = "mqtt.cloud.yandex.net";
const int MQTT_PORT = 8883;
const int MQTT_BUFFER_SIZE = 1024;
const int MQTT_KEEP_ALIVE = 15;

// Pin definitions
#define DEBUG_SERIAL Serial
#define DEBUG_SERIAL_BAUDRATE 9600
#define LED_PIN LED_BUILTIN
#define BLINKER_OUTPUT_PIN D1

// MQTT data
const String DEVICE_TOPIC_PREFIX = String("$devices/") + YC_DEVICE_ID + String("/");
const String COMMAND_TOPIC = DEVICE_TOPIC_PREFIX + String("commands");
const String EVENT_TOPIC = DEVICE_TOPIC_PREFIX + String("events");
const String STATE_TOPIC = DEVICE_TOPIC_PREFIX + String("state");
const int PUBLISH_STATE_DELAY = 1000;


// Global objects
WiFiClientSecure wifiClient;
PubSubClient mqttClient(wifiClient);
BearSSL::X509List x509(YC_ROOT_CA);

// Device state
enum DeviceState {
    DEVICE_OFF = 0,
    DEVICE_ON = 1
};

class Diode {
private:
    DeviceState currentState;
    
public:
    Diode() : currentState(DEVICE_OFF) {}
    
    void init() {
        pinMode(BLINKER_OUTPUT_PIN, OUTPUT);
        pinMode(LED_PIN, OUTPUT);
        lightDown();
        DEBUG_SERIAL.println("Diode initialized");
    }
    
    void lightUp() {
        digitalWrite(BLINKER_OUTPUT_PIN, HIGH);
        digitalWrite(LED_PIN, LOW);  // build it LED is inverted
        currentState = DEVICE_ON;
        DEBUG_SERIAL.println("Diode light up");
    }
    
    void lightDown() {
        digitalWrite(BLINKER_OUTPUT_PIN, LOW);
        digitalWrite(LED_PIN, HIGH);  // build it LED is inverted
        currentState = DEVICE_OFF;
        DEBUG_SERIAL.println("Diode turned off");
    }

    void publishCurrentStateNow() {
        publishStateChange();
    }
    
private:
    void publishStateChange() {
        if (mqttClient.connected()) {
            String stateMessage = String("{\"state\":\"") + (currentState == DEVICE_ON ? "on" : "off") + "\"}";
            mqttClient.publish(STATE_TOPIC.c_str(), stateMessage.c_str());
            DEBUG_SERIAL.println("Published state: " + stateMessage);
        }
    }
};

class WiFiManager {
public:
    static void connect() {
        DEBUG_SERIAL.print("Connecting to WiFi");
        WiFi.begin(SSID, SSID_PASSWORD);
        
        int attempts = 0;
        while (WiFi.status() != WL_CONNECTED && attempts < 30) {
            delay(1000);
            DEBUG_SERIAL.print(".");
            attempts++;
        }
        
        if (WiFi.status() == WL_CONNECTED) {
            DEBUG_SERIAL.println("\nWiFi Connected!");
            DEBUG_SERIAL.print("IP Address: ");
            DEBUG_SERIAL.println(WiFi.localIP());
        } else {
            DEBUG_SERIAL.println("\nWiFi Connection Failed!");
        }
    }
    
    static bool isConnected() {
        return WiFi.status() == WL_CONNECTED;
    }
};

class MQTTManager {
private:
    static Diode* diode;
    
public:
    static void setDiode(Diode* p) {
        diode = p;
    }
    
    static void init() {
        wifiClient.setInsecure();
        mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
        mqttClient.setCallback(messageCallback);
        mqttClient.setBufferSize(MQTT_BUFFER_SIZE);
        mqttClient.setKeepAlive(MQTT_KEEP_ALIVE);
        
        DEBUG_SERIAL.println("MQTT Manager initialized");
    }
    
    static void connect() {
        if (mqttClient.connected()) {
            return;
        }
        
        DEBUG_SERIAL.print("Connecting to Yandex IoT Core as ");
        DEBUG_SERIAL.println(YC_DEVICE_ID);
        
        int attempts = 0;
        while (!mqttClient.connected() && attempts < 5) {
            if (mqttClient.connect("SmartPusherClient", YC_DEVICE_ID, MQTT_PASSWORD)) {
                DEBUG_SERIAL.println("MQTT Connected!");
                
                // Subscribe to command topics
                if (mqttClient.subscribe(COMMAND_TOPIC.c_str())) {
                    DEBUG_SERIAL.println("Subscribed to: " + COMMAND_TOPIC);
                } else {
                    DEBUG_SERIAL.println("Failed to subscribe to commands");
                }
                
                // Publish connection event
                publishConnectionEvent();
             
            } else {
                DEBUG_SERIAL.print("MQTT connection failed, rc=");
                DEBUG_SERIAL.print(mqttClient.state());
                DEBUG_SERIAL.println(" retrying in 5 seconds");
                delay(5000);
                attempts++;
            }
        }
    }
    
    static void loop() {
        if (mqttClient.connected()) {
            mqttClient.loop();
        } else {
            DEBUG_SERIAL.println("MQTT disconnected, attempting reconnect...");
            connect();
        }
    }
    
    static bool isConnected() {
        return mqttClient.connected();
    }
    
private:
    static void messageCallback(char* topic, byte* payload, int length) {
        DEBUG_SERIAL.println("entering messageCallback");
        String topicStr = String(topic);
        String payloadStr = "";
        
        for (int i = 0; i < length; i++) {
            payloadStr += (char)payload[i];
        }
        
        DEBUG_SERIAL.println("MQTT Message received:");
        DEBUG_SERIAL.println("Topic: " + topicStr);
        DEBUG_SERIAL.println("Payload: " + payloadStr);
        
        // Process command
        processCommand(payloadStr);
    }
    
    static void processCommand(const String& command) {
        DEBUG_SERIAL.println("entering processCommand");
        if (!diode) {
            DEBUG_SERIAL.println("Error: Diode not initialized");
            return;
        }
        
        if (command == "1") {
            DEBUG_SERIAL.println("Command: Turn on the light");
            diode->lightUp();
        } else if (command == "0") {
            DEBUG_SERIAL.println("Command: Turn off the light");
            diode->lightDown();
        } else if (command == "state") {
            DEBUG_SERIAL.println("Command: state");
            diode->publishCurrentStateNow();
        } else {
            DEBUG_SERIAL.println("Unknown command: " + command);
        }
    }
    
    static void publishConnectionEvent() {
        String connectMessage = String("{\"device_id\":\"") + YC_DEVICE_ID + 
                               "\",\"version\":\"" + VERSION + 
                               "\",\"type\":\"" + DEVICE_TYPE + 
                               "\",\"status\":\"connected\"}";
        String connectTopic = STATE_TOPIC + String("/connection");
        
        if (mqttClient.publish(connectTopic.c_str(), connectMessage.c_str())) {
            DEBUG_SERIAL.println("Published connection event");
        } else {
            DEBUG_SERIAL.println("Failed to publish connection event");
        }
    }
};

// Static member definition
Diode* MQTTManager::diode = nullptr;

// Global instances
Diode diode;

void setup() {
    DEBUG_SERIAL.begin(DEBUG_SERIAL_BAUDRATE);
    delay(1000);
    
    DEBUG_SERIAL.println("=================================");
    DEBUG_SERIAL.println("Smart Home Diode Device");
    DEBUG_SERIAL.println("Version: " + String(VERSION));
    DEBUG_SERIAL.println("Device ID: " + String(YC_DEVICE_ID));
    DEBUG_SERIAL.println("=================================");
    
    // Initialize components
    diode.init();
    MQTTManager::setDiode(&diode);
    MQTTManager::init();
    
    // Connect to WiFi
    WiFiManager::connect();
    
    if (WiFiManager::isConnected()) {
        // Connect to MQTT
        MQTTManager::connect();
    }
    
    // Initialize OTA updates
    setupOta();
    
    DEBUG_SERIAL.println("Setup completed");
}

void loop() {
    // Check WiFi connection
    if (!WiFiManager::isConnected()) {
        DEBUG_SERIAL.println("WiFi disconnected, attempting reconnect...");
        WiFiManager::connect();
        delay(5000);
        return;
    }
    
    // Handle MQTT
    MQTTManager::loop();
    
    // Handle OTA updates
    loopOta();
    
    // Small delay to prevent watchdog issues
    yield();
}