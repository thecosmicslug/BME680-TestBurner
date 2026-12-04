/***************************************************************************
  This project is designed for running on a device with the BME680 sensor.
  It is for testing and running the burn-in period, based on the Adafruit sample code.
  
  This is a library for the BME680 gas, humidity, temperature & pressure sensor

  Designed specifically to work with the Adafruit BME680 Breakout
  ----> http://www.adafruit.com/products/3660

  These sensors use I2C or SPI to communicate, 2 or 4 pins are required
  to interface.

  Adafruit invests time and resources providing this open source code,
  please support Adafruit and open-source hardware by purchasing products
  from Adafruit!

  Written by Limor Fried & Kevin Townsend for Adafruit Industries.
  BSD license, all text above must be included in any redistribution

***************************************************************************/

#include <Wire.h>
#include <SPI.h>
#include <FS.h>
#include <SPIFFS.h>
#include <Adafruit_Sensor.h>
#include "Adafruit_BME680.h"
#include <ArduinoJson.h>

//* Uncomment the line below if using a v1 PCB.
////#define USE_OLD_PINMAP

//* Uncomment the line below to only read the BME680 sensor once. (Useful for calibration).
#define ONLY_READ_BME680_ONCE

//* Time between reads (seconds).
#define READ_INTERVAL                   3

#ifdef USE_OLD_PINMAP
    //* v1 was wasting power from the CS pin on the BME680 and the voltage divider, 
    //* software supports it, but it lacks the MOSFETs to shut-down battery drain & cannot detect if running from USB.
    #define BATTERY_ADC                     10                  // Pin to read battery voltage. 
    #define LDR_PWR                         37                  // Power pin connected to the LDR.
    #define BME_CS                          48                  // BME680->CS
    #define BME_MOSI                        13                  // BME680->SDA
    #define BME_SCK                         21                  // BME680->SCL
    #define BME_MISO                        47                  // BME680->SDO
    #define VBAT_EN                         0                   // !! NOT AVAILABLE ON V1 PCB.
    #define USB_ADC                         0                   // !! NOT AVAILABLE ON V1 PCB.
    #define WAKE_BTN                        0                   // !! NOT AVAILABLE ON V1 PCB.
    #define PCB_VERSION                     "v2.0"              // Technically v1 was an ESP8266 project!
#else
    //* v2 use the standard SPI pins for the BME680, and using RTC_GPIO pins for battery and LDR sensing.
    //* has MOSFETs to prevent battery drain & can detect if running from USB.
    #define BATTERY_ADC                     3                   // Pin to read battery voltage. 
    #define USB_ADC                         4                   // Pin to check if USB is connected.
    #define LDR_PWR                         7                   // Pin connected to power the LDR. 
    #define BME_CS                          10                  // BME680->CS
    #define BME_SCK                         11                  // BME680->SCL
    #define BME_MOSI                        12                  // BME680->SDA
    #define BME_MISO                        13                  // BME680->SDO
    #define VBAT_EN                         14                  // Pin to enable battery-voltage reading.
    #define WAKE_BTN                        17                  // Pin to wake the device.
    #define PCB_VERSION                     "v3.0"              // 3rd time's the charm!
#endif

//* These Pins are the same across both PCB revisions.
#define LED_RUN                         18                    // Show LED when powered on.     (D1 on PCB)
#define LED_ACTIVE                      8                     // Show LED when reading sensor. (D2 on PCB)
#define LDR_ADC                         9                     // Pin to read LDR.              (D3 on PCB)
#define WAKE_BUTTON_PIN_BITMASK (1ULL << WAKE_BTN)            // Used for the ext1 wake button.

//Adafruit_BME680 bme;                                        // I2C
//Adafruit_BME680 bme(BME_CS);                                // hardware SPI
Adafruit_BME680 bme(BME_CS, BME_MOSI, BME_MISO,  BME_SCK);    // custom SPI
//* Banner
bool WakeButtonPressed = false;
unsigned long LoopMillis = 0;

//* SPIFFS JSON Configuration Handling
char device_id[32] = "YOUR_DEVICE_ID";
char firebase_user[32] = "";
char firebase_pass[32] = "";
char firebase_url[80] = "";
char firebase_api[80] = "";
char deepsleep_inteval[6] = "";
char bme680_heater_temp[10] = "";
char bme680_heater_time[10] = "";
signed char bme680_temp_offset[10] = {0};
signed char bme680_humidity_offset[10] = {0};
bool bUseLEDs = true;

//* Loads custom parameters from /config.json on SPIFFS.
void ConfigRead() {

  Serial.printf_P(PSTR("Checking SPIFFS... "));
  if (SPIFFS.begin()) {
    if (SPIFFS.exists("/config.json")) {

      //* file exists, reading and loading
      Serial.printf_P(PSTR("OK!\r\nReading config file... "));
      File configFile = SPIFFS.open("/config.json", "r");

      if (configFile) {

        Serial.printf_P(PSTR("OK!\r\n"));
        size_t size = configFile.size();

        //* Allocate a buffer to store contents of the file.
        std::unique_ptr<char[]> buf(new char[size]);
        configFile.readBytes(buf.get(), size);

        DynamicJsonDocument json(1024);
        auto deserializeError = deserializeJson(json, buf.get());
        if ( ! deserializeError ) {

          //* Load JSON
          strcpy(firebase_user, json["firebase_user"]);
          strcpy(firebase_pass, json["firebase_pass"]);
          strcpy(firebase_url, json["firebase_url"]);
          strcpy(firebase_api, json["firebase_api"]);
          strcpy(device_id, json["device_id"]);
          strcpy(deepsleep_inteval, json["sleep_inteval"]);

          //* Offsets are floats.
          dtostrf(json["temp_offset"], -4, 2,(char *)bme680_temp_offset);
          dtostrf(json["humidity_offset"], -4, 2, (char *)bme680_humidity_offset);

          //* Heater settings
          strcpy(bme680_heater_temp, json["heater_temp"]);
          strcpy(bme680_heater_time, json["heater_time"]);

          //* LEDs are boolean.
          bUseLEDs = (bool(json["use_leds"])) ;

          //Print config values from SPIFFS.
          Serial.printf_P(PSTR("firebase_user: %s\r\n"),firebase_user);
          Serial.printf_P(PSTR("firebase_pass: %s\r\n"),firebase_pass);
          Serial.printf_P(PSTR("firebase_url: %s\r\n"),firebase_url);
          Serial.printf_P(PSTR("firebase_api: %s\r\n"),firebase_api);
          Serial.printf_P(PSTR("device_id: %s\r\n"),device_id);
          Serial.printf_P(PSTR("deepsleep_inteval: %s\r\n"),deepsleep_inteval);
          Serial.printf_P(PSTR("use_leds: %s\r\n"), bUseLEDs ? "true" : "false");
          Serial.printf_P(PSTR("temp_offset: %s\r\n"),bme680_temp_offset);
          Serial.printf_P(PSTR("humidity_offset: %s\r\n"),bme680_humidity_offset);
          Serial.printf_P(PSTR("heater_temp: %s\r\n"),bme680_heater_temp);
          Serial.printf_P(PSTR("heater_time: %s\r\n"),bme680_heater_time);

        }
      }
    }else{
      Serial.printf_P(PSTR("config.json not found!\r\n"));
    }
  }else{
    Serial.printf_P(PSTR("Failed! SPIFFS not mounted.\r\n"));
  }
}


bool isUsbConnected() {

    //* V1 boards lack USB detection so we assume power-saving.
  #ifdef USE_OLD_PINMAP
    return false;
  #endif

  // Ensure full 0-3.1V ADC range (in case LDR used ADC_0db earlier)
  analogSetPinAttenuation(USB_ADC, ADC_11db);
  gpio_pullup_dis((gpio_num_t)USB_ADC);
  gpio_pulldown_dis((gpio_num_t)USB_ADC);
  delay(20);

  // Freshly charged NiMH (>2550 mV) AND discharging NiMH (<2330 mV) -> Battery Mode
  // Regulated 5V USB / Testpoint (2330 - 2550 mV) -> USB Mode
  int vin_sw_mv = analogReadMilliVolts(USB_ADC);
  return (vin_sw_mv >= 2280 && vin_sw_mv <= 2620);
}

//* Version information.
void GetDebugInfo(){

  Serial.print(F("\r\n"));
  #ifdef USE_OLD_PINMAP
    Serial.println(F("BME680 tester/burn-in program. v1 PCB"));
  #else
    Serial.println(F("BME680 tester/burn-in program. v2 PCB"));
  #endif
  Serial.printf_P(PSTR("Arduino Core: v%s\r\n"), ESP.getCoreVersion());
  Serial.printf_P(PSTR("ESP SDK: %s\r\n"), ESP.getSdkVersion());
  Serial.printf_P(PSTR("Binary Compiled: %s %s\r\n"),__DATE__,__TIME__);
  Serial.print(F("\r\n"));
}

//* Read Battery Voltage.
void ReadBattery(){

  unsigned int BatteryLevel = 0;

  //* for v2 PCBs, we neeed to enable the battery mosfet first.
  #ifndef USE_OLD_PINMAP
    //* Enable Battery mosfet, give it time to open.
    pinMode(VBAT_EN, OUTPUT);
    digitalWrite(VBAT_EN, HIGH);
    delay(100);
  #endif

  //* Read the battery voltage from the ADC pin.
  unsigned int adcValue = analogRead(BATTERY_ADC);

  //* Shut off the battery mosfet to save power on v2 PCBs.
  #ifndef USE_OLD_PINMAP
    digitalWrite(VBAT_EN, LOW);
  #endif

  //* Cap the ADC value to min/max first
  if (adcValue > 2900) {
    adcValue = 2900;
  }
  if (adcValue < 2000) {
    adcValue = 2000; 
  }

  //* Work out the percentage.
  BatteryLevel = map(adcValue, 2000, 2900, 0, 100);
  Serial.printf_P(PSTR("Battery Level: %i\r\n"), BatteryLevel);

}

// Check the "Wake" button.
bool CheckWakeButton(){

  //* No Wake button for v1 PCBs, we can check for double-resets instead.
  #ifdef USE_OLD_PINMAP
      //* No wake button available on v1 PCBs.
      return false;
  #else
    pinMode(WAKE_BTN, INPUT);
    int buttonState = digitalRead(WAKE_BTN);
    if (buttonState == HIGH) {
      return true;
    }
    return false;
  #endif

}

//* Check the LDR sensor.
void ReadLDR(){

  //* biases the  photodiode loop so it never sits in the 0V dead zone.
  pinMode(LDR_PWR, INPUT_PULLUP);

  //* 0dB focuses the ADC on the 0V to 0.95V window.
  analogSetPinAttenuation(LDR_ADC, ADC_0db);
  delayMicroseconds(50);

  //* Read ADC and convert to percentage.
  int rawReading = analogRead(LDR_ADC);
  unsigned int LDRLevel = 0;

  //* Restore ADC attenuation to full-scale range.
  analogSetPinAttenuation(LDR_ADC, ADC_11db);

  LDRLevel = map(rawReading, 0, 500, 0, 100);  
  Serial.printf_P(PSTR("LDR Level: %i\r\n"), LDRLevel);
  
}

//* Attempt I2C if the BME680 is not responding in SPI mode.
void checkI2CMode() {

  Serial.println(F("Checking for I2C mode... "));

  pinMode(BME_CS, INPUT);
  pinMode(BME_MISO, INPUT);

  Wire.begin(BME_MOSI, BME_SCK, 100000); // SDA = MOSI, SCL = SCK at 100kHz
  for (uint8_t addr : {0x76, 0x77}) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf_P(PSTR("BME680 responded in I2C mode at 0x%02X!\n"), addr);
      return;
    }
  }
  Serial.println(F("No response in I2C mode either."));
}

//* Read Chip ID from BME68X sensor.
void checkRawChipID() {

  pinMode(BME_CS, OUTPUT);
  pinMode(BME_SCK, OUTPUT);
  pinMode(BME_MOSI, OUTPUT);
  pinMode(BME_MISO, INPUT_PULLDOWN);

  digitalWrite(BME_SCK, LOW);
  digitalWrite(BME_CS, LOW);

  shiftOut(BME_MOSI, BME_SCK, MSBFIRST, 0xD0 | 0x80);
  uint8_t chipID = shiftIn(BME_MISO, BME_SCK, MSBFIRST);
  digitalWrite(BME_CS, HIGH);

  Serial.printf("0x%02X\r\n", chipID);
}

//* Setup function for initializing the program.
void setup() {

  //* Banner
  Serial.begin(115200);
  GetDebugInfo();
  ConfigRead();

  // Check USB/Battery status.
  Serial.print(F("Checking Power source... "));
  if (isUsbConnected()){
    Serial.println(F("USB."));
  }else{
    Serial.println(F("Battery."));
    ReadBattery();
  }
  
  // Check LDR sensor.
  ReadLDR();

  // Check Wake button.
  Serial.print(F("Checking Wake button-press... "));
  if (CheckWakeButton()) {
    Serial.println(F("Detected!!!"));
  }else{
    Serial.println(F("NONE."));
  }

  //* Show Raw Chip ID
  Serial.print(F("Reading BME680 Chip ID... "));
  checkRawChipID();

  //* Turn on BME680 sensor
  Serial.print(F("Turning on BME680... "));
  if (!bme.begin()) {
    Serial.println(F("ERROR!!"));
    Serial.println(F("Could not find a valid BME680 sensor, check connections!!"));
    checkI2CMode();
    Serial.println(F("[Test Program Failed]"));
    while (1);
  }
  Serial.println(F("OK!!"));

  //* Turn on LED to show we are running the loop.
  pinMode(LED_RUN, OUTPUT);
  digitalWrite(LED_RUN, HIGH);

  pinMode(LED_ACTIVE, OUTPUT);
  digitalWrite(LED_ACTIVE, LOW);

  Serial.print(F("Configuring BME680 sensor.. "));

  // Set up oversampling and filter initialization
  bme.setTemperatureOversampling(BME680_OS_8X);
  bme.setHumidityOversampling(BME680_OS_2X);
  bme.setPressureOversampling(BME680_OS_4X);
  bme.setIIRFilterSize(BME680_FILTER_SIZE_3);
  bme.setGasHeater(320, 300); // 320*C for 300 ms

  Serial.println(F("OK!!"));
  Serial.println(F("Entering main loop..."));
  Serial.print(F("\r\n"));

  //* Start Loop timing
  LoopMillis = millis();
}

//* Main loop function.
void loop() {

  //* Get the current time in milliseconds since the program started.
  unsigned long MillisTemp = millis();

  // Turn off LED if wake button is pressed
  if(CheckWakeButton()){
    digitalWrite(LED_RUN, LOW);
    WakeButtonPressed = true;
  }

  //* Check if its time to read the sensor.
  if (MillisTemp - LoopMillis >= READ_INTERVAL * 1000) {

    //* Turn on LED to show we are reading the sensor.
    digitalWrite(LED_ACTIVE, HIGH);

    //* Perform a reading of the sensor.
    Serial.print(F("Reading BME680... "));
    if (! bme.performReading()) {
      //WE FAILED!!
      Serial.println(F("ERROR!! Failed to perform reading."));
      //* Turn off LED to show we are done reading.
      digitalWrite(LED_ACTIVE, LOW);
      //* Reset the timer
      LoopMillis = millis();
      return;
    }

    Serial.println(F("OK!!"));

    //* Show the results.
    Serial.print(F("Temperature = "));
    Serial.print(bme.temperature);
    Serial.println(F(" *C"));

    Serial.print(F("Pressure = "));
    Serial.print(bme.pressure / 100.0);
    Serial.println(F(" hPa"));

    Serial.print(F("Humidity = "));
    Serial.print(bme.humidity);
    Serial.println(F(" %"));

    Serial.print(F("Gas = "));
    Serial.print(bme.gas_resistance / 1000.0);
    Serial.println(F(" KOhms"));

    // Check Wake button
    Serial.print(F("Checking Wake button-press... "));
    if (WakeButtonPressed) {
      Serial.println(F("Detected!!!"));
      WakeButtonPressed = false;
      digitalWrite(LED_RUN, HIGH);
    }else{
      Serial.println(F("NONE."));
    }

    Serial.println();

    //* If ONLY_READ_BME680_ONCE is defined, stop the loop after the first reading to avoid UART flooding.
    #ifdef ONLY_READ_BME680_ONCE
      Serial.println(F("[Test Program Completed]"));
      while (1);
    #endif
    
    //* Turn off activity LED to show we are done reading.
    digitalWrite(LED_ACTIVE, LOW);

    //* Reset the timer
    LoopMillis = millis();

  }

}
