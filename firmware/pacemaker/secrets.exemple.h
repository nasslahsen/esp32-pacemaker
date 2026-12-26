// Modèle : copier ce fichier en secrets.h (même dossier) et remplir.
// secrets.h est ignoré par git : les clés ne partent jamais sur GitHub.
// Ces valeurs passent avant celles gardées en mémoire. Une commande série
// (wifi_nom, ts_cle, id...) les change seulement jusqu'au prochain démarrage.
#pragma once
#define TS_CLE_ECRITURE ""      // ThingSpeak > canal > API Keys > Write API Key
#define WIFI_NOM ""             // partage de connexion du téléphone (2,4 GHz)
#define WIFI_MDP ""
#define ID_CARTE "pm-um6ss"     // identifiant MQTT (le tableau de bord suit celui-ci)
#define LATITUDE  33.9802f      // position fixe du patient : HUIM6, Rabat
#define LONGITUDE -6.8571f
#define MDP_POINT_ACCES "a-changer-avant-usage"   // mot de passe du WiFi Pacemaker-ESP32, 8 caracteres minimum
