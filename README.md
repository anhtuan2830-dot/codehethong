# ESP32 6-eye analog + Raspberry Pi

1. In `esp32_6eye_raspberry.ino`, replace `YOUR_ROUTER_WIFI` and
   `YOUR_ROUTER_PASSWORD` with the same router Wi-Fi used by the Raspberry Pi.
2. Upload the sketch, open Serial Monitor at 115200 baud, and note `ESP32 IP`.
3. Set `ESP32_URL` in Raspberry Pi `python_service/config.json` to
   `http://<ESP32_IP>/qr`, then restart `camera_service.py`.
4. Calibrate the six sensors while the robot is idle:

   `curl -X POST http://<ESP32_IP>/calibrate`

   Move the sensor array across both the black line and the floor for eight
   seconds. Calibration persists in ESP32 flash.

The API rejects a new A/B/C command while a mission is underway. Inventory
`pause` and `resume` preserve the current route, so Google Sheets capacity can
safely stop and restart the robot.
