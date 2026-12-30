// Template: copy this file to secrets.h (same folder) and fill it in.
// Git ignores secrets.h, so the keys never reach GitHub.
// These values win over the ones saved on the board. A serial command
// (wifi_nom, ts_cle, id...) changes them only until the next restart.
#pragma once
#define TS_CLE_ECRITURE ""      // ThingSpeak > channel > API Keys > Write API Key
#define WIFI_NOM ""             // Wi-Fi name, for example a phone hotspot (2.4 GHz)
#define WIFI_MDP ""             // Wi-Fi password
#define ID_CARTE "pm-um6ss"     // MQTT id (the dashboard follows this one)
#define LATITUDE  33.9802f      // fixed position of the patient: HUIM6, Rabat
#define LONGITUDE -6.8571f
#define MDP_POINT_ACCES "change-me-before-use"   // password of the board's own Wi-Fi, 8 characters or more
