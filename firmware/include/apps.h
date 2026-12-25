#pragma once

#include <stdint.h>
#include "ui.h"

// Each app runs until the user backs out (long push), then returns to the launcher.
void appMesh();
void appClock();
void appWeather();
void appGps();
void appLevel();
void appTimer();
void appStopwatch();
void appFluid();
void appWifi();
void appBattery();
void appSettings();
void appSystem();
void appCat();
void appBirthday();
bool birthdayToday();       // Settings > Birthday is today (the clock is known)

void chargeMode();  // charging screen; returns when the lever turns the board on
bool chargeScreenShown();  // chargeMode() is running

// Background parts of apps, run from powerService()
void gpsService();          // trip odometer
void birthdayService();     // the once-a-day greeting (may open the cake)
bool timerAlarmDue();
uint32_t timerMsLeft();     // 0 while no countdown runs
void timerRing();           // the alarm screen, until dismissed
bool stopwatchRunning();
