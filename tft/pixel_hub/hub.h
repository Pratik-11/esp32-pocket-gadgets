// Shared between the hub (pixel_hub.ino) and the generated app_*.cpp files.
#pragma once
#include <Adafruit_ST7735.h>
extern Adafruit_ST7735 gTft;           // the one display
extern uint16_t* gFrame;
extern GFXcanvas1 gBig;               // one shared 320x40 canvas for smooth text               // the one 160x128 frame buffer, shared by every app
extern volatile bool hubSpotifyActive; // Spotify's network task only polls while Spotify is open
#define HUB_APP(ns) namespace ns { void setup(); void loop(); }
HUB_APP(app_weather) HUB_APP(app_spotify) HUB_APP(app_spaceship) HUB_APP(app_breaker) HUB_APP(app_sleeping) HUB_APP(app_aquarium) HUB_APP(app_coolface)
