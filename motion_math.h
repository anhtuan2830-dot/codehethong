#pragma once
#include <math.h>
#include <stdint.h>

namespace Motion {
constexpr float PI_F = 3.14159265358979323846f;
constexpr float MOTOR_PPR = 11.0f;
constexpr float GEAR_RATIO = 21.3f;
constexpr float COUNTS_PER_REV = MOTOR_PPR * GEAR_RATIO * 4.0f;
constexpr float WHEEL_DIAMETER_MM = 65.0f;
constexpr float TRACK_WIDTH_MM = 300.0f;
constexpr float MM_PER_COUNT = PI_F * WHEEL_DIAMETER_MM / COUNTS_PER_REV;
constexpr float FREE_RPM = 280.0f;
constexpr float BASE_RPM = 90.0f;       // ~0.204 m/s; start slower on the floor.
constexpr float TURN_RPM = 70.0f;
constexpr float MAX_RPM = 110.0f;
constexpr float BASE_PWM = 200.0f;      // Loaded motor bias, not a minimum or RPM.
constexpr float MAX_PWM = 255.0f;
constexpr float SPEED_INTEGRAL_LIMIT = MAX_PWM;
constexpr float SPEED_KP = 0.8f;
constexpr float SPEED_KI = 2.0f;
constexpr float SPEED_KD = 0.01f;
constexpr float LINE_KP = 45.0f;        // error normalized to [-1,1]; output RPM
constexpr float LINE_KI = 0.0f;
constexpr float LINE_KD = 1.2f;         // derivative uses elapsed seconds
constexpr float LINE_STEER_SIGN = 1.0f; // flip if sensor index order is reversed

constexpr float clamp(float value, float low, float high) {
  return value < low ? low : value > high ? high : value;
}
constexpr float absFloat(float value) { return value < 0 ? -value : value; }
// One quadrature cycle is four counts. Invalid two-bit jumps count as zero.
constexpr int8_t quadratureDelta(uint8_t previous, uint8_t next) {
  return previous == next || (previous ^ next) == 3 ? 0
    : (((previous >> 1) ^ (next & 1)) ? 1 : -1);
}
constexpr float rpmFromCounts(int32_t delta, float dt) {
  return dt > 0 ? delta * 60.0f / (COUNTS_PER_REV * dt) : 0;
}
constexpr float turnDegrees(int32_t leftDelta, int32_t rightDelta) {
  return (rightDelta - static_cast<float>(leftDelta)) * MM_PER_COUNT
    / TRACK_WIDTH_MM * 180.0f / PI_F;
}

struct WheelPID {
  float integral = 0, previousError = 0, derivative = 0;
  int direction = 0;
  bool initialized = false;
  constexpr void reset() { integral = previousError = derivative = 0; direction = 0; initialized = false; }
  constexpr float step(float target, float measured, float dt) {
    if (absFloat(target) < 0.5f || dt <= 0) { reset(); return 0; }
    const int sign = target > 0 ? 1 : -1;
    if (sign != direction) { reset(); direction = sign; }
    const float error = absFloat(target) - sign * measured;
    const float rawD = initialized ? (error - previousError) / dt : 0;
    derivative += 0.2f * (rawD - derivative);
    // Encoder feedback may reduce duty below the requested loaded-drive bias,
    // including to zero when a wheel is overspeeding.
    const float feedForward = BASE_PWM;
    const float candidateI = clamp(integral + SPEED_KI * error * dt,
                                  -SPEED_INTEGRAL_LIMIT, SPEED_INTEGRAL_LIMIT);
    const float proposed = feedForward + SPEED_KP * error + candidateI + SPEED_KD * derivative;
    // Permit integration only inside bounds or when it releases saturation.
    if ((proposed >= 0 && proposed <= MAX_PWM) || (proposed > MAX_PWM && error < 0)
        || (proposed < 0 && error > 0)) integral = candidateI;
    previousError = error; initialized = true;
    return sign * clamp(feedForward + SPEED_KP * error + integral + SPEED_KD * derivative, 0, MAX_PWM);
  }
};

struct LinePID {
  float integral = 0, previousError = 0, derivative = 0;
  bool initialized = false;
  constexpr void reset() { integral = previousError = derivative = 0; initialized = false; }
  constexpr float step(float error, float dt) {
    if (dt <= 0) return 0;
    const float rawD = initialized ? (error - previousError) / dt : 0;
    derivative += 0.25f * (rawD - derivative);
    integral = clamp(integral + error * dt, -1.0f, 1.0f);
    previousError = error; initialized = true;
    return LINE_STEER_SIGN * clamp(LINE_KP * error + LINE_KI * integral + LINE_KD * derivative, -65.0f, 65.0f);
  }
};
}
