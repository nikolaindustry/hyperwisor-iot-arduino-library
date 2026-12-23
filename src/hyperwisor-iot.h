#ifndef HYPERWISOR_IOT_H
#define HYPERWISOR_IOT_H

#include <Arduino.h>
#include <WiFi.h>
#include "nikolaindustry-realtime.h"
#include "hyperwisor-hsc.h"
#include <WebServer.h>
#include <Preferences.h>
#include <Update.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <sys/time.h>

// Heat map data point structure
/**
 * @brief Structure representing a single point in a heat map visualization
 * 
 * Used with updateHeatMap() function to create visual representations
 * of sensor data distributions across a 2D area.
 */
struct HeatMapPoint {
  int x;        ///< X coordinate on the heat map (pixels)
  int y;        ///< Y coordinate on the heat map (pixels)
  int value;    ///< Intensity/value at this point (sensor reading)
};

// 3D model update structure
/**
 * @brief Structure for updating 3D model properties in a 3D widget
 * 
 * Contains all transform and material properties for 3D models
 * displayed in Hyperwisor's 3D viewer widgets.
 */
struct ThreeDModelUpdate {
  String modelId;         ///< Unique identifier for the model
  float position[3];      ///< X, Y, Z position coordinates
  float rotation[3];      ///< Rotation around X, Y, Z axes (degrees)
  float scale[3];         ///< Scale factors for X, Y, Z axes
  String color;           ///< Hex color code (e.g., "#FF0000")
  float metalness;        ///< Metallic appearance (0.0 = non-metallic, 1.0 = metallic)
  float roughness;        ///< Surface roughness (0.0 = smooth, 1.0 = rough)
  float opacity;          ///< Transparency (0.0 = invisible, 1.0 = opaque)
  bool wireframe;         ///< Wireframe display mode (true/false)
  bool visible;           ///< Visibility flag (true = show, false = hide)
};

typedef std::function<void(JsonObject &msg)> UserCommandCallback;

class HyperwisorIOT
{
public:

  /**
   * @brief Constructor for HyperwisorIOT class
   */
  HyperwisorIOT();

  /**
   * @brief Initialize the Hyperwisor IoT device
   * 
   * This function initializes WiFi connection, sets up the real-time
   * communication layer, and prepares the device for cloud communication.
   * Should be called once in the setup() function.
   */
  void begin();

  /**
   * @brief Main loop handler for Hyperwisor IoT device
   * 
   * This function must be called repeatedly in the loop() function.
   * It handles WiFi reconnection, processes incoming messages,
   * and maintains the real-time connection with Hyperwisor cloud.
   */
  void loop();

  /**
   * @brief Set API credentials for Hyperwisor cloud authentication
   * 
   * @param apiKey Your Hyperwisor API key from the dashboard
   * @param secretKey Your Hyperwisor secret key from the dashboard
   * 
   * @note Call this before begin() to authenticate your device
   */
  void setApiKeys(const String &apiKey, const String &secretKey);

  /**
   * @brief Set callback handler for custom user commands
   * 
   * @param cb Callback function that receives JsonObject with command data
   * 
   * Use this to handle custom commands sent from the Hyperwisor dashboard.
   * The callback will receive a JSON object containing the command details.
   * 
   * Example:
   * ```cpp
   * device.setUserCommandHandler([](JsonObject &cmd) {
   *   if (cmd.containsKey("action")) {
   *     String action = cmd["action"].as<String>();
   *     // Handle action
   *   }
   * });
   * ```
   */
  void setUserCommandHandler(UserCommandCallback cb);

  /**
   * @brief Answer the command currently being handled.
   *
   * Every command gets an answer. A caller that cannot hear back is guessing
   * about hardware, and that is the whole reason this exists: a person can
   * look at the pump, a rule or an AI cannot. See docs/signals-v1-spec.md §4
   * in the platform repo for the contract.
   *
   * Call one of these from inside your command handler. If you call none, the
   * library acknowledges on your behalf when the handler returns, so silence
   * is impossible — including from a sketch that never thought about it. That
   * automatic answer is marked `auto` so the platform can tell "the firmware
   * confirmed, and here is the state" from "the firmware did not object".
   *
   * Replying twice is ignored; the first answer wins.
   *
   * ```cpp
   * device.setUserCommandHandler([](JsonObject &msg) {
   *   JsonObject p = device.findParams(msg["payload"], "PUMP", "SET_STATE");
   *   if (p.isNull()) return;                       // not for us; auto-ack
   *   if (dryRunLock) { device.replyError("refused", "dry-run lock is set"); return; }
   *   setPump(strcmp(p["state"] | "OFF", "ON") == 0);
   *   device.replyOk([](JsonObject &state) { state["pump"] = pumpOn ? "ON" : "OFF"; });
   * });
   * ```
   */
  void replyOk();

  /** @brief Done, and here is what the signals now read.
   *  Spec R4: the reply carries resulting state, so a caller can verify its
   *  own work rather than assume it. */
  void replyOk(std::function<void(JsonObject &state)> stateBuilder);

  /** @brief Refused. `reason` is shown to a person, so write it for one.
   *  "dry-run lock is set" beats "ERR_017". */
  void replyError(const char *code, const char *reason);

  /** @brief Started, and it takes a while — a tank fill, an OTA.
   *
   *  Not optional politeness. Without it a caller sees a timeout, assumes
   *  failure and retries, which on a pump means starting it twice.
   *  @param handle something to ask about later
   *  @param etaSeconds rough duration; 0 if unknown */
  void replyAccepted(const char *handle, uint32_t etaSeconds);

  /** @brief Whether the command in hand asked for an answer.
   *  False for a command from an older caller that set no id — there is
   *  nothing to correlate a reply with, so nothing is sent. */
  bool replyExpected() const { return replyId.length() > 0; }

  /**
   * @brief Called when the secure channel comes up or goes down.
   *
   * `true` means authenticated and ready to send; `false` means the socket
   * dropped. Use it to re-publish widget state on reconnect — the dashboard
   * keeps no memory of what it was last told, so without this a reconnected
   * device shows stale values until something happens to change them.
   *
   * ```cpp
   * device.setConnectionStatusHandler([](bool online) {
   *   if (online) publishEverything();
   * });
   * ```
   */
  void setConnectionStatusHandler(std::function<void(bool)> cb);

  /**
   * Declare the firmware version this sketch was built as, e.g. "1.4.0".
   *
   * The device announces it once per connection and the platform stores it, so
   * the dashboard can show what a unit is running without asking it, and a
   * manufacturer can see the version of a customer's unit without needing
   * permission to command that unit.
   *
   * Call it BEFORE begin(). What a sketch declares wins over the version left
   * in NVS by the last OTA, because flashing over USB replaces the firmware
   * without touching NVS -- so NVS alone goes stale and reports a version that
   * is no longer on the chip. Declare nothing and the NVS value is used; with
   * neither, the device reports nothing rather than a misleading default.
   */
  void setFirmwareVersion(const String &version);

  /**
   * Override the provisioning access point's name and password.
   *
   * Call it BEFORE begin(). Without it the SSID is "Hyperwisor-XXXXXX", where
   * XXXXXX is the last three bytes of this chip's MAC, and the password is a
   * published default.
   *
   * THE DEFAULT PASSWORD IS NOT A SECRET. It is compiled into every binary, so
   * anyone with the library knows it. It exists so a board is reachable out of
   * the box, not to keep anyone out — the provisioning window is short and the
   * portal only accepts Wi-Fi credentials. A product that ships to the public
   * should set its own here, printed on the unit or its box, and treat the
   * access point as physically rather than cryptographically protected.
   */
  void setProvisioningAP(const String &ssid, const String &password);

  /**
   * Override only the provisioning access point's name, keeping the library's
   * default password.
   *
   * Call it BEFORE begin(). Use this when the name is what matters -- a
   * customer looking for your brand in their phone's Wi-Fi list -- and the
   * published default password is acceptable. Read the warning above before
   * shipping: that password is in every binary.
   *
   * Like the two-argument form, the name you give is used exactly. The MAC
   * suffix is only appended to the library's own default, so two of your
   * boards in setup mode at the same bench will advertise the same SSID.
   * Append something per-unit yourself if that matters:
   *
   *   hyperwisor.setProvisioningAP("Acme-Boiler-" + hyperwisor.macSuffix());
   */
  void setProvisioningAP(const String &ssid);

  /**
   * Override only the provisioning access point's password, keeping the
   * library's default name.
   *
   * Call it BEFORE begin(). The default name still gets this chip's MAC
   * suffix, so units stay distinguishable; only the password changes.
   *
   * WPA2 needs at least 8 characters. A shorter one is refused -- the radio
   * would otherwise fall back to an OPEN access point, which is worse than
   * the published default and gives no sign that it happened. An empty
   * password is taken as a deliberate open network and allowed.
   */
  void setProvisioningPassword(const String &password);

  /**
   * Set the name this device shows under in a router's client list.
   *
   * Call it BEFORE begin(). This is the DHCP hostname. Without it every unit
   * appears as "NIKOLAINDUSTRY_Device", so a house with four of them has four
   * identical rows and no way to tell which is which.
   *
   * Routers only accept letters, digits and hyphens, so anything else -- a
   * space, an underscore, an accent -- is turned into a hyphen, and the result
   * is trimmed to 32 characters. "Kitchen Boiler" arrives as "Kitchen-Boiler".
   * A name that sanitises to nothing is ignored rather than leaving the device
   * nameless.
   *
   * Some routers cache the first hostname they saw for a MAC address, so a
   * unit that has already joined may keep its old name until its lease expires
   * or the router is restarted.
   */
  void setDeviceName(const String &name);

  /**
   * The name that will be given to the router, after sanitising.
   *
   * Read it back to see what setDeviceName() actually kept -- useful when a
   * name contained characters a hostname cannot carry.
   */
  String getDeviceName();

  /**
   * The last three bytes of this chip's MAC, as six hex characters.
   *
   * Useful for building a name that is unique per unit. Read from the eFuse,
   * so it is correct before begin() -- unlike WiFi.macAddress(), which has
   * nothing to report until Wi-Fi has started and answers with zeros.
   */
  String macSuffix();

  /**
   * @brief Send custom message to a target device/dashboard
   * 
   * @param targetId Target device ID or dashboard ID to send message to
   * @param payloadBuilder Function to build the JSON payload
   * 
   * This is a low-level function for sending custom JSON messages.
   * Most widget updates have dedicated helper functions.
   * 
   * Example:
   * ```cpp
   * device.sendTo(targetId, [](JsonObject &payload) {
   *   payload["customField"] = "value";
   * });
   * ```
   */
  void sendTo(const String &targetId, std::function<void(JsonObject &)> payloadBuilder);

  /**
   * @brief Save GPIO pin state to persistent storage
   * 
   * @param pin GPIO pin number
   * @param state Pin state (HIGH/LOW or 1/0)
   * 
   * Saves the state so it can be restored after reboot.
   */
  void saveGPIOState(int pin, int state);

  /**
   * @brief Load previously saved GPIO pin state
   * 
   * @param pin GPIO pin number
   * @return int Saved pin state (HIGH/LOW), or -1 if not found
   */
  int loadGPIOState(int pin);

  /**
   * @brief Restore all saved GPIO states from persistent storage
   * 
   * Useful for maintaining output states after power cycle.
   */
  void restoreAllGPIOStates();

  /**
   * @brief Get the unique device ID
   * 
   * @return String Device ID (ESP32 MAC address or custom ID)
   */
  String getDeviceId();

  /**
   * @brief Get the user ID associated with this device
   * 
   * @return String User ID from provisioning/credentials
   */
  String getUserId();

  /**
   * @brief Set WiFi credentials for automatic connection
   * 
   * @param ssid WiFi network name
   * @param password WiFi password
   * 
   * Credentials are saved in NVS and reused on next boot.
   */
  void setWiFiCredentials(const String &ssid, const String &password);

  // --- Hyperwisor Secure Channel ---
  // There is nothing to turn on. begin() generates or loads the device's on-chip
  // P-256 key, connects to the secure relay and authenticates with a signed
  // challenge. Security is not a mode the sketch chooses, so there is no API for
  // choosing it — the only thing worth overriding is where the relay lives.

  /** Point the device at a different relay. Rarely needed; the default is the
   *  production relay. Call before begin(). */
  void setRelayHost(const String &relayHost, uint16_t port = 443);
  String getPublicKeyBase64();
  bool registerPublicKey(const String &functionsBaseUrl, const String &userAuthToken);

  /**
   * @brief Set custom device ID (overrides default)
   * 
   * @param deviceId Custom device identifier
   * 
   * Call before begin() if you want to use a custom device ID.
   */
  void setDeviceId(const String &deviceId);

  /**
   * @brief Set custom user ID
   * 
   * @param userId User identifier to associate with device
   */
  void setUserId(const String &userId);

  /**
   * @brief Set all credentials at once
   * 
   * @param ssid WiFi network name
   * @param password WiFi password
   * @param deviceId Device ID
   * @param userId User ID (optional, can be empty)
   * 
   * Convenience function to set all credentials before provisioning.
   */
  void setCredentials(const String &ssid, const String &password, const String &deviceId, const String &userId = "");

  /**
   * @brief Clear all saved credentials from NVS storage
   * 
   * Use this to reset device to factory settings.
   */
  void clearCredentials();

  /**
   * @brief Check if device has valid credentials
   * 
   * @return true If WiFi and device credentials are configured
   * @return false If credentials are missing
   */
  bool hasCredentials();

  /**
   * @brief Send sensor data to Hyperwisor data logger
   * 
   * @param targetId Target dashboard/device ID
   * @param configId Data logger configuration ID
   * @param dataList List of sensor name-value pairs
   * 
   * Example:
   * ```cpp
   * device.send_Sensor_Data_logger(targetId, configId, {
   *   {"Temperature", 25.5},
   *   {"Humidity", 60.2},
   *   {"Pressure", 1013.25}
   * });
   * ```
   */
  void send_Sensor_Data_logger(const String &targetId, const String &configId, std::initializer_list<std::pair<const char *, float>> dataList);

  /**
   * @brief Update widget with string value
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param value String value to display
   * 
   * Works with text widgets, number displays, and status indicators.
   */
  void updateWidget(const String &targetId, const String &widgetId, const String &value);

  /**
   * @brief Update widget with numeric value
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param value Float value to display
   * 
   * Works with gauge widgets, progress bars, and numeric displays.
   */
  void updateWidget(const String &targetId, const String &widgetId, float value);

  /**
   * @brief Update widget with array of float values
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param values Vector of float values
   * 
   * Used for multi-point widgets like graphs and charts.
   */
  void updateWidget(const String &targetId, const String &widgetId, const std::vector<float> &values);

  /**
   * @brief Update widget with array of integer values
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param values Vector of integer values
   * 
   * Used for multi-point widgets like graphs and charts.
   */
  void updateWidget(const String &targetId, const String &widgetId, const std::vector<int> &values);

  /**
   * @brief Update widget with array of string values
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param values Vector of string values
   * 
   * Used for list widgets or multi-label displays.
   */
  void updateWidget(const String &targetId, const String &widgetId, const std::vector<String> &values);

  /**
   * @brief Show dialog popup on dashboard
   * 
   * @param targetId Target dashboard/device ID
   * @param title Dialog title
   * @param description Dialog message content
   * @param icon Icon type: "info" (default), "warning", "success", "error", "risk"
   * 
   * Displays a modal dialog to users on the Hyperwisor dashboard.
   */
  void showDialog(const String &targetId, const String &title, const String &description, const String &icon = "info");

  /**
   * @brief Show info dialog
   * 
   * @param targetId Target dashboard/device ID
   * @param title Dialog title
   * @param description Dialog message content
   * 
   * Convenience wrapper for showDialog() with info icon.
   */
  void info(const String &targetId, const String &title, const String &description);

  /**
   * @brief Show warning dialog
   * 
   * @param targetId Target dashboard/device ID
   * @param title Dialog title
   * @param description Dialog message content
   * 
   * Convenience wrapper for showDialog() with warning icon.
   */
  void warning(const String &targetId, const String &title, const String &description);

  /**
   * @brief Show success dialog
   * 
   * @param targetId Target dashboard/device ID
   * @param title Dialog title
   * @param description Dialog message content
   * 
   * Convenience wrapper for showDialog() with success icon.
   */
  void success(const String &targetId, const String &title, const String &description);

  /**
   * @brief Show error dialog
   * 
   * @param targetId Target dashboard/device ID
   * @param title Dialog title
   * @param description Dialog message content
   * 
   * Convenience wrapper for showDialog() with error icon.
   */
  void error(const String &targetId, const String &title, const String &description);

  /**
   * @brief Show risk/critical alert dialog
   * 
   * @param targetId Target dashboard/device ID
   * @param title Dialog title
   * @param description Dialog message content
   * 
   * Convenience wrapper for showDialog() with risk icon for critical alerts.
   */
  void risk(const String &targetId, const String &title, const String &description);

  /**
   * @brief Update flight attitude indicator widget
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param roll Roll angle in degrees (-180 to 180)
   * @param pitch Pitch angle in degrees (-90 to 90)
   * 
   * Updates artificial horizon/attitude indicator for drones or aircraft.
   */
  void updateFlightAttitude(const String &targetId, const String &widgetId, float roll, float pitch);

  /**
   * @brief Update widget position and size on dashboard
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param x X coordinate in pixels
   * @param y Y coordinate in pixels
   * @param w Width in pixels
   * @param h Height in pixels
   * @param r Rotation angle in degrees (0, 90, 180, 270), default 0
   * 
   * Dynamically reposition and resize widgets on the dashboard.
   */
  void updateWidgetPosition(const String &targetId, const String &widgetId, int x, int y, int w, int h, int r = 0);

  /**
   * @brief Update countdown timer widget
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param hours Hours remaining
   * @param minutes Minutes remaining
   * @param seconds Seconds remaining
   * 
   * Updates a countdown timer display on the dashboard.
   */
  void updateCountdown(const String &targetId, const String &widgetId, const String &hours, const String &minutes, const String &seconds);

  /**
   * @brief Update heat map visualization widget
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param dataPoints Vector of HeatMapPoint structures with x, y, value
   * 
   * Creates or updates a heat map visualization from sensor data points.
   * Each point contains coordinates (x, y) and an intensity value.
   * 
   * Example:
   * ```cpp
   * std::vector<HeatMapPoint> points;
   * HeatMapPoint point;
   * point.x = 100; point.y = 100; point.value = sensorReading;
   * points.push_back(point);
   * device.updateHeatMap(targetId, widgetId, points);
   * ```
   */
  void updateHeatMap(const String &targetId, const String &widgetId, const std::vector<HeatMapPoint> &dataPoints);

  /**
   * @brief Update 3D model widget with new model URL
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param modelUrl URL to 3D model file (.glb, .gltf)
   * 
   * Loads a new 3D model into a 3D viewer widget.
   */
  void update3DModel(const String &targetId, const String &widgetId, const String &modelUrl);

  /**
   * @brief Update 3D widget with multiple model transformations
   * 
   * @param targetId Target dashboard/device ID
   * @param widgetId Widget ID from Hyperwisor dashboard
   * @param models Vector of ThreeDModelUpdate structures
   * 
   * Updates position, rotation, scale, color, and material properties
   * of 3D models in a 3D scene widget.
   * 
   * ThreeDModelUpdate structure includes:
   * - modelId: Identifier for the model
   * - position[3]: X, Y, Z coordinates
   * - rotation[3]: Rotation around X, Y, Z axes
   * - scale[3]: Scale factors for each axis
   * - color: Hex color string (e.g., "#FF0000")
   * - metalness: 0.0-1.0 metallic appearance
   * - roughness: 0.0-1.0 surface roughness
   * - opacity: 0.0-1.0 transparency
   * - wireframe: true/false wireframe mode
   * - visible: true/false visibility
   */
  void update3DWidget(const String &targetId, const String &widgetId, const std::vector<ThreeDModelUpdate> &models);

  /**
   * @brief Send device status report to dashboard
   * 
   * @param targetId Target dashboard/device ID
   * 
   * Sends current device status including WiFi signal, uptime,
   * memory usage, and other system metrics to the dashboard.
   */
  void sendDeviceStatus(const String &targetId);
  
  /**
   * @brief Initialize NTP time synchronization
   * 
   * Sets up Network Time Protocol to get accurate time from internet.
   * Called automatically by begin(), but can be called manually if needed.
   */
  void initNTP();

  /**
   * @brief Set timezone for NTP time
   * 
   * @param timezone Timezone string (e.g., "UTC0", "EST5EDT", "CET-1")
   * 
   * Must be called after initNTP() to set correct local time.
   * Format: Standard timezone abbreviation + offset from UTC.
   */
  void setTimezone(const char* timezone);

  /**
   * @brief Get current network time as formatted string
   * 
   * @return String Current time in HH:MM:SS format
   * 
   * Requires NTP to be initialized.
   */
  String getNetworkTime();

  /**
   * @brief Get current network date as formatted string
   * 
   * @return String Current date in YYYY-MM-DD format
   * 
   * Requires NTP to be initialized.
   */
  String getNetworkDate();

  /**
   * @brief Get current network date and time as formatted string
   * 
   * @return String Current date and time in YYYY-MM-DD HH:MM:SS format
   * 
   * Requires NTP to be initialized.
   */
  String getNetworkDateTime();

  /**
   * @brief Insert data into Hyperwisor database
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param deviceId Device ID to associate data with
   * @param tableName Database table name
   * @param dataBuilder Function to build JSON data record
   * 
   * Example:
   * ```cpp
   * device.insertDatainDatabase(productId, deviceId, "sensor_readings", 
   *   [](JsonObject &data) {
   *     data["temperature"] = 25.5;
   *     data["humidity"] = 60.2;
   *   });
   * ```
   */
  void insertDatainDatabase(const String &productId, const String &deviceId, const String &tableName, std::function<void(JsonObject &)> dataBuilder);

  /**
   * @brief Insert data into database and get response
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param deviceId Device ID to associate data with
   * @param tableName Database table name
   * @param dataBuilder Function to build JSON data record
   * @return DynamicJsonDocument Server response with inserted data ID
   * 
   * Returns server response including the auto-generated data ID.
   */
  DynamicJsonDocument insertDatainDatabaseWithResponse(const String &productId, const String &deviceId, const String &tableName, std::function<void(JsonObject &)> dataBuilder);

  /**
   * @brief Insert several rows in one request (1–100). Use this when a device
   *        collects readings and sends them together: one HTTPS request instead
   *        of one per reading saves power, data and server load.
   *
   * @param productId Product ID from Hyperwisor dashboard
   * @param deviceId Device ID to associate data with
   * @param tableName Database table name
   * @param count Number of rows (1–100)
   * @param rowBuilder Called once per row with its index and an empty JSON object to fill
   * @return true when every row was stored
   *
   * Example:
   * ```cpp
   * float temps[10];  // filled once a minute
   * device.insertDatainDatabaseBatch(productId, device.getDeviceId(), "sensor_readings", 10,
   *   [&](int i, JsonObject &row) { row["temperature"] = temps[i]; });
   * ```
   */
  bool insertDatainDatabaseBatch(const String &productId, const String &deviceId, const String &tableName, int count, std::function<void(int, JsonObject &)> rowBuilder);

  /**
   * @brief Retrieve data from database
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param tableName Database table name
   * @param limit Maximum number of records to retrieve (default 50)
   * 
   * Fetches recent records from the specified database table.
   */
  void getDatabaseData(const String &productId, const String &tableName, int limit = 50);

  /**
   * @brief Retrieve data from database with response
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param tableName Database table name
   * @param limit Maximum number of records to retrieve (default 50)
   * @return DynamicJsonDocument Query results
   * 
   * Returns retrieved records as JSON document.
   */
  DynamicJsonDocument getDatabaseDataWithResponse(const String &productId, const String &tableName, int limit = 50);

  /**
   * @brief Update existing database record
   * 
   * @param dataId ID of the record to update
   * @param dataBuilder Function to build updated JSON data
   * 
   * Example:
   * ```cpp
   * device.updateDatabaseData(dataId, [](JsonObject &data) {
   *   data["status"] = "completed";
   * });
   * ```
   */
  void updateDatabaseData(const String &dataId, std::function<void(JsonObject &)> dataBuilder);

  /**
   * @brief Update database record and get response
   * 
   * @param dataId ID of the record to update
   * @param dataBuilder Function to build updated JSON data
   * @return DynamicJsonDocument Server response
   */
  DynamicJsonDocument updateDatabaseDataWithResponse(const String &dataId, std::function<void(JsonObject &)> dataBuilder);

  /**
   * @brief Delete database record
   * 
   * @param dataId ID of the record to delete
   */
  void deleteDatabaseData(const String &dataId);

  /**
   * @brief Delete database record and get response
   * 
   * @param dataId ID of the record to delete
   * @return DynamicJsonDocument Server response
   */
  DynamicJsonDocument deleteDatabaseDataWithResponse(const String &dataId);

  /**
   * @brief Register/onboard new device with Hyperwisor
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param userId User ID to associate device with
   * @param deviceName Friendly name for the device
   * @param deviceIdentifier Unique hardware identifier (MAC, serial number)
   * 
   * Registers a new device in the Hyperwisor system.
   */
  void onboardDevice(const String &productId, const String &userId, const String &deviceName, const String &deviceIdentifier);

  /**
   * @brief Register device and get response with device details
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param userId User ID to associate device with
   * @param deviceName Friendly name for the device
   * @param deviceIdentifier Unique hardware identifier
   * @return DynamicJsonDocument Server response with device credentials
   * 
   * Returns device ID and other credentials assigned by Hyperwisor.
   */
  DynamicJsonDocument onboardDeviceWithResponse(const String &productId, const String &userId, const String &deviceName, const String &deviceIdentifier);

  /**
   * @brief Send SMS message via Hyperwisor service
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param to Recipient phone number (with country code)
   * @param message SMS message content
   * 
   * Sends SMS notification through Hyperwisor's SMS gateway.
   */
  void sendSMS(const String &productId, const String &to, const String &message);

  /**
   * @brief Send SMS and get delivery confirmation
   * 
   * @param productId Product ID from Hyperwisor dashboard
   * @param to Recipient phone number (with country code)
   * @param message SMS message content
   * @return DynamicJsonDocument Server response with delivery status
   */
  DynamicJsonDocument sendSMSWithResponse(const String &productId, const String &to, const String &message);

  /**
   * @brief Authenticate user with email and password
   * 
   * @param email User email address
   * @param password User password
   * 
   * Authenticates against Hyperwisor user database.
   */
  void authenticateUser(const String &email, const String &password);

  /**
   * @brief Authenticate user and get session token
   * 
   * @param email User email address
   * @param password User password
   * @return DynamicJsonDocument Server response with auth token
   * 
   * Returns authentication token for subsequent API calls.
   */
  DynamicJsonDocument authenticateUserWithResponse(const String &email, const String &password);


  // JSON utility functions
  JsonObject findCommand(JsonObject& payload, const char* commandName);
  JsonObject findAction(JsonObject& payload, const char* commandName, const char* actionName);
  JsonObject findParams(JsonObject& payload, const char* commandName, const char* actionName);

private:
  // WiFi & Real-time Communication
  nikolaindustryrealtime realtime;
  HyperwisorHSC hsc;
  bool securityEnabled = false;
  // Where the relay lives. Overridable via setRelayHost(); begin() uses it.
  String _relayHost = "hyperwisor-realtime-secure.onrender.com";
  uint16_t _relayPort = 443;
  /** Brings up HSC. Called by begin() — not part of the public API, because
   *  security is not optional. */
  void startSecureChannel();
  WebServer server;
  DNSServer dnsServer;
  HTTPClient http;

  // Core functions
  void setupMessageHandler();
  void performOTA(const char *otaUrl);
  void getcredentials();
  String declaredFirmware;   // set by setFirmwareVersion(); wins over NVS
  void startAPMode();
  void handle_provision();
  void connectToWiFi();
  String getSuccessHtml();
  String getErrorHtml(String errorMessage);
  void resyncTimeNonBlocking();  // Re-configure SNTP without blocking the loop



  // User-defined command callback
  UserCommandCallback userCommandCallback = nullptr;

  // The command being handled right now: its correlation id, who to answer,
  // and whether an answer has already gone. Cleared once the handler returns.
  String replyId, replyTo;
  bool replySent = false;
  void sendReply(const char *result, std::function<void(JsonObject &)> extra);

  // Credentials and config
  String ssid, password, userid, deviceid, productid, email, loaclip, macid, newtarget, versionid;
  String apiKey, secretKey;

  // AP Mode
  // Provisioning access point. The SSID gets a per-device suffix at startAPMode()
  // so two unprovisioned boards on one bench are telling apart, and so a customer
  // joins their own device rather than a neighbour's. See setProvisioningAP().
  // The name a router shows for this device. Settable with setDeviceName();
  // the default is what every unit reported before that existed.
  String deviceLabel = "NIKOLAINDUSTRY_Device";
  String apSSID = "Hyperwisor-Setup";
  String apPassword = "0123456789";
  bool apNameFixed = false;   // true once a sketch has set its own
  String fversion = "0.0.1";

  // Retry Logic
  unsigned long lastReconnectAttempt = 0;
  const unsigned long reconnectInterval = 10000;
  int retryCount = 0;
  const int maxRetries = 6;
  // Last-resort watchdog: reboot ONLY if WiFi itself stays down this long.
  // A WebSocket/cloud-only outage never triggers a reboot.
  const unsigned long wifiRebootTimeout = 300000;  // 5 minutes
  
  // NTP
  bool ntpInitialized = false;
  String timezone = "UTC0";  // Default to UTC
};

#endif
