/**
 * WiFiProvisioning Example
 *
 * Naming the device, from the sketch:
 *   - the setup access point a customer looks for in their Wi-Fi list
 *   - the name the router shows once the device has joined
 *
 * Both have to be set BEFORE begin(). The access point is raised inside
 * begin(), and the router name goes out in the DHCP request, so a call made
 * afterwards has nothing left to change.
 *
 * How provisioning works:
 *   1. On first boot, with no stored credentials, the device raises its own
 *      access point.
 *   2. The customer joins it and the app hands over Wi-Fi credentials.
 *   3. The device saves them and restarts onto the router.
 *
 * Note that step 1 only happens when there are NO stored credentials. A
 * device given credentials in code never raises the access point, and never
 * registers its security key either, so the relay refuses it as an unknown
 * device. Let provisioning do it.
 */

#include <hyperwisor-iot.h>

HyperwisorIOT device;

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n=== WiFi Provisioning Example ===\n");

  // --- The setup access point ------------------------------------------
  // Default: "Hyperwisor-Setup-XXXXXX", XXXXXX being the last three bytes of
  // this chip's MAC, with the library's published password.
  //
  // Name only, keeping that password:
  device.setProvisioningAP("Acme-Boiler-" + device.macSuffix());
  //
  // Name and your own password — do this for anything that ships to the
  // public, and print the password on the unit:
  // device.setProvisioningAP("Acme-Boiler", "your-own-password");
  //
  // Or change only the password, keeping the library's default name:
  // device.setProvisioningPassword("your-own-password");
  //
  // WPA2 needs 8 characters or more. A shorter one is refused rather than
  // quietly bringing the network up with no password at all.
  //
  // The name you give is used exactly as written. The MAC suffix is only
  // appended to the library's own default, which is why it is added by hand
  // above — without it, two of your boards in setup mode at the same bench
  // advertise the same network and a customer can configure the wrong one.

  // --- The name the router shows ---------------------------------------
  // Without this every unit appears as "NIKOLAINDUSTRY_Device", so four of
  // them in one house are four identical rows in the router's client list.
  // Spaces and underscores are not valid in a hostname and become hyphens,
  // so this one reaches the router as "Acme-Boiler-Kitchen".
  device.setDeviceName("Acme Boiler Kitchen");

  if (device.hasCredentials()) {
    Serial.println("Device is already provisioned.");

    // Uncomment to force re-provisioning. The device forgets its Wi-Fi and
    // raises the access point again on the next boot.
    // device.clearCredentials();
  } else {
    Serial.println("Device is NOT provisioned - raising the setup network.");
    Serial.println("Join \"Acme-Boiler-" + device.macSuffix() + "\" and use the Hyperwisor app.");
  }

  // Raises the access point if there are no credentials, otherwise connects.
  device.begin();

  if (device.hasCredentials()) {
    Serial.println("\nConnected.");
    Serial.println("Device ID: " + device.getDeviceId());
    Serial.println("User ID:   " + device.getUserId());
  }
}

void loop() {
  device.loop();
}
