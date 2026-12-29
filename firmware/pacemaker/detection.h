// Détection des battements : seuil fixe, ou seuil qui s'adapte à l'amplitude de chaque battement.
// Sans Arduino, pour que le même code tourne sur la carte et dans les tests sur PC.
#pragma once
#include <stdint.h>

const int DET_PENTE   = 10;   // pente mesurée sur 20 ms (10 échantillons à 500 Hz)
const int DET_LISSAGE = 16;   // puis lissée sur 32 ms

struct Detecteur {
  // réglages (ceux du seuil adaptatif sont choisis par test_pc/ecg_reels.py sur de vrais ECG)
  bool     automatique = false;
  int      seuilFixe   = 2500;  // ADC, pour le seuil fixe
  int      plancher    = 100;   // pente la plus faible acceptée (ADC par 20 ms) : au-dessous, c'est du bruit
  int      hautPct     = 60;    // seuil juste après la période réfractaire, en % du pic habituel
  int      basPct      = 20;    // seuil atteint après descenteMs sans battement
  uint32_t descenteMs  = 500;

  // état
  int      x1 = 0;
  int      passe[DET_PENTE] = {0}, pentes[DET_LISSAGE] = {0};
  int      iPasse = 0, iPente = 0, n = 0;
  int32_t  somme = 0;
  int      pente = 0;           // signal comparé au seuil adaptatif
  int      picHabituel = 0, pic = 0;
  int      seuil = 0;           // dernier seuil utilisé
  bool     mesurePic = false;

  // Un échantillon toutes les 2 ms. depuisEvt : temps depuis le dernier battement détecté ou stimulé.
  // Renvoie vrai quand un battement commence.
  bool echantillon(int x, uint32_t depuisEvt, uint32_t refractaire) {
    bool hors = depuisEvt >= refractaire;
    bool battement = automatique ? adaptatif(x, depuisEvt, refractaire, hors)
                                 : (seuil = seuilFixe, hors && x1 < seuilFixe && x >= seuilFixe);
    x1 = x;
    return battement;
  }

  // Oublie le signal passé, avant de reprendre l'écoute.
  void recommencer(int x) {
    for (int k = 0; k < DET_LISSAGE; k++) pentes[k] = 0;
    n = 0; somme = 0; pente = 0; picHabituel = 0; mesurePic = false; x1 = x;
  }

 private:
  bool adaptatif(int x, uint32_t depuisEvt, uint32_t refractaire, bool hors) {
    if (n == 0) for (int k = 0; k < DET_PENTE; k++) passe[k] = x;   // pas de fausse pente au démarrage
    int d = x - passe[iPasse];
    passe[iPasse] = x; iPasse = (iPasse + 1) % DET_PENTE;
    if (d < 0) d = -d;                                              // QRS vers le haut ou vers le bas
    somme += d - pentes[iPente]; pentes[iPente] = d; iPente = (iPente + 1) % DET_LISSAGE;
    pente = somme / DET_LISSAGE;
    if (n < DET_PENTE + DET_LISSAGE) { n++; return false; }

    // Le pic du dernier battement détecté se mesure pendant la période réfractaire
    if (mesurePic) {
      if (pente > pic) pic = pente;
      if (hors) {
        // un battement isolé très ample (extrasystole) ne doit pas masquer les suivants
        int p = picHabituel && pic > 2 * picHabituel ? 2 * picHabituel : pic;
        picHabituel = picHabituel ? picHabituel + (p - picHabituel) / 4 : p;
        mesurePic = false;
      }
    }
    if (!hors) return false;

    uint32_t dt = depuisEvt - refractaire;
    int pct = dt >= descenteMs ? basPct : hautPct - (int)((hautPct - basPct) * dt / descenteMs);
    seuil = picHabituel * pct / 100;
    if (seuil < plancher) seuil = plancher;
    if (pente < seuil) return false;
    mesurePic = true; pic = pente;
    return true;
  }
};
