#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>

// F() garde les textes dans la mémoire du programme pour économiser la RAM.
typedef const __FlashStringHelper *Texte;

// Branchements

// Les couleurs du Simon suivent le même ordre pour les LED, les notes et les boutons.
const byte TRA = 2;  // sortie A de la molette
const byte TRB = 3;  // sortie B de la molette
const byte BUZZER = 1;
const byte FEUX[] = {7, 8, 9};
const byte LED_SIMON[] = {10, 11, 12, 13};  // rouge, jaune, vert, bleu
const unsigned int NOTES[] = {262, 330, 392, 523};

// Les broches sont rangées dans le même ordre que les touches.
// CONFIRM et BACK sont les deux touches du module. CLIC correspond à la molette.
enum Touche { CONFIRM, CLIC, BACK, ROUGE, JAUNE, VERT, BLEU, NB_TOUCHES };
const byte BROCHES[] = {4, 5, 6, A3, A0, A1, A2};

U8G2_SH1106_128X64_NONAME_1_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

// Réglages et variables

const int TRANSITIONS_PAR_CRAN = 4;  // 4 changements de signal pour un cran
const int SENS_MOLETTE = -1;
const unsigned long ANTI_REBOND_US = 12000;  // 12 ms
const unsigned long LIMITE_F1_US = 3000000UL;  // 3 s
const int PAS_ANGLE = 3;  // 3° par cran de molette
const int TOLERANCE_ANGLE = 9;
const unsigned long DUREE_MODELE = 1650;  // en ms
const unsigned long DUREE_INTRO = 1800;   // en ms
const int MAX_SIMON = 64;
const unsigned int AUCUN = 65535;  // pas encore de score

enum Jeu { F1, SIMON, ANGLE, TIMING };

// Un état correspond à une étape du menu ou d'un jeu.
enum Etat {
  INTRO, MENU, REGLES, PRET, RECORDS, NOUVEAU, RESULTAT,
  FEUX_F1, GO_F1, DEMO_SIMON, SAISIE_SIMON,
  MODELE_ANGLE, SAISIE_ANGLE, JAUGE, TOUCHE_TIMING
};

Etat etat = MENU;
byte jeu = F1;
byte selection = 0;
unsigned int records[4];
unsigned int score;
bool nouveauRecord;
Texte bilan;
unsigned long debut;
unsigned long dernierDessin;
unsigned long dernierePanne;
bool rafraichir = true;
bool repriseEcran = false;
bool hasardInitialise = false;
byte imageIntro = 0;

// On garde les mêmes informations pour chacun des sept boutons.
struct Bouton {
  bool brut;                  // dernière lecture de la broche
  bool stable;                // état retenu après 12 ms
  bool appui;                 // nouvel appui à traiter dans loop()
  bool contactEnCours;
  unsigned long changementUs;
  unsigned long premierContactUs;
  unsigned long appuiUs;      // heure retenue pour le chrono de F1
  byte positionContact;
  byte positionAppui;         // position retenue pour le Timing
};

Bouton boutons[NB_TOUCHES];
bool validationPossible = false;
bool retourMolettePossible = true;
volatile int transitions = 0;
volatile bool ancienA;
volatile bool ancienB;
int resteMolette = 0;

// Réflexes F1
byte nbFeux;
unsigned int attenteFeux;
unsigned long extinctionUs;

// Simon
byte sequenceSimon[MAX_SIMON];
byte niveau;
byte indexSimon;
bool ledAllumee;
bool couleurDisponible[4];
int echoCouleur = -1;
unsigned long debutEcho;

// Reproduction d'angle
int cibleAngle;
int angleJoueur;

// Timing parfait
byte cibleJauge;
byte positionJauge;
byte rayonJauge;
byte positionVisible;
unsigned int dureeTraversee;
unsigned int serie;
unsigned int recordAvantSerie;
bool jaugeVisible = false;

// Molette et boutons

// Interruption sur les deux voies. L'ordre des changements donne le sens.
void lireMolette() {
  bool a = digitalRead(TRA);
  bool b = digitalRead(TRB);

  if (a != ancienA && b == ancienB) {
    if (a == b) {
      transitions++;
    } else {
      transitions--;
    }
  } else if (b != ancienB && a == ancienA) {
    if (a != b) {
      transitions++;
    } else {
      transitions--;
    }
  }
  ancienA = a;
  ancienB = b;
}

// On copie le compteur sans risquer une interruption en cours de lecture.
int lireCrans() {
  noInterrupts();
  int variation = transitions;
  transitions = 0;
  interrupts();

  resteMolette += variation;
  int crans = resteMolette / TRANSITIONS_PAR_CRAN;
  resteMolette %= TRANSITIONS_PAR_CRAN;
  return crans * SENS_MOLETTE;
}

// Une touche en cours de stabilisation compte aussi comme occupée.
bool boutonOccupe(int touche) {
  const Bouton &bouton = boutons[touche];
  bool enfonce = bouton.brut || bouton.stable;
  bool enAttente = bouton.contactEnCours || bouton.appui;
  return enfonce || enAttente;
}

// Le clic de la molette et CONFIRM peuvent se fermer presque en même temps.
bool moletteRelachee() {
  return !boutonOccupe(CLIC) && !boutonOccupe(CONFIRM);
}

// BACK sert aussi de bouton de jeu sur ces écrans.
bool backSertAValider() {
  if (jeu == SIMON && (etat == REGLES || etat == PRET || etat == RESULTAT)) {
    return true;
  }
  return etat == FEUX_F1 || etat == GO_F1 || etat == JAUGE;
}

// Le rouge est réservé au retour ou à une couleur du Simon.
bool peutValider(int touche) {
  if (touche == ROUGE) {
    return false;
  }
  if (touche == BACK) {
    return backSertAValider();
  }
  return true;
}

// On attend que toutes les touches de validation soient relâchées.
bool actionsRelachees() {
  for (int i = 0; i < NB_TOUCHES; i++) {
    if (peutValider(i) && boutonOccupe(i)) {
      return false;
    }
  }
  return true;
}

// Le contact peut s'ouvrir et se refermer plusieurs fois pendant un appui.
// On garde le tout premier instant, mais chaque rebond relance les 12 ms.
void lireBouton(int i, byte position, unsigned long maintenantUs) {
  Bouton &bouton = boutons[i];  // on modifie directement la case du tableau
  bool enfonce = digitalRead(BROCHES[i]) == LOW;

  if (enfonce != bouton.brut) {
    bouton.brut = enfonce;
    bouton.changementUs = maintenantUs;

    if (enfonce && !bouton.stable && !bouton.contactEnCours) {
      bouton.contactEnCours = true;
      bouton.premierContactUs = maintenantUs;
      bouton.positionContact = position;

      // En Timing, il faut avoir vu la jauge avant de pouvoir jouer.
      if (etat == JAUGE && !jaugeVisible && i != ROUGE) {
        validationPossible = false;
      }
    }
  }

  if (maintenantUs - bouton.changementUs < ANTI_REBOND_US) {
    return;
  }

  if (!enfonce) {
    bouton.stable = false;
    bouton.contactEnCours = false;
    return;
  }

  // Un bouton maintenu ne compte qu'une fois.
  if (!bouton.stable) {
    bouton.stable = true;
    if (!bouton.appui) {
      bouton.appui = true;
      bouton.appuiUs = bouton.premierContactUs;
      bouton.positionAppui = bouton.positionContact;
    }
  }
}

void lireBoutons(byte position) {
  unsigned long maintenantUs = micros();
  for (int i = 0; i < NB_TOUCHES; i++) {
    lireBouton(i, position, maintenantUs);
  }
  if (!validationPossible && actionsRelachees()) {
    validationPossible = true;
  }
}

// Si deux appuis arrivent dans le même tour de boucle, le premier compte.
int lireAction() {
  if (!validationPossible) {
    return -1;
  }

  int premier = -1;
  unsigned long maintenantUs = micros();
  unsigned long attenteMax = 0;
  for (int i = 0; i < NB_TOUCHES; i++) {
    if (peutValider(i) && boutons[i].appui) {
      unsigned long attente = maintenantUs - boutons[i].appuiUs;
      if (premier == -1 || attente > attenteMax) {
        premier = i;
        attenteMax = attente;
      }
    }
  }

  if (premier != -1) {
    validationPossible = false;
  }
  return premier;
}

// Dans le Simon, le rouge est une couleur. On quitte avec la molette ou BACK.
bool retourDemande() {
  if (etat == DEMO_SIMON || etat == SAISIE_SIMON) {
    if (moletteRelachee()) {
      retourMolettePossible = true;
    }
    bool clicMolette = retourMolettePossible && boutons[CLIC].appui;
    return clicMolette || boutons[BACK].appui;
  }
  if (boutons[ROUGE].appui) {
    return true;
  }
  // Sur certains écrans, BACK sert à valider ou à jouer.
  if (backSertAValider() || etat == TOUCHE_TIMING) {
    return false;
  }
  return boutons[BACK].appui;
}

// Changement d'écran et scores

// Coupe les sorties quand on change de jeu.
void toutEteindre() {
  for (int i = 0; i < 3; i++) {
    digitalWrite(FEUX[i], LOW);
  }
  for (int i = 0; i < 4; i++) {
    digitalWrite(LED_SIMON[i], LOW);
  }
  noTone(BUZZER);
  echoCouleur = -1;
}

// À chaque changement d'écran, on attend le relâchement du bouton utilisé.
void aller(Etat suivant) {
  etat = suivant;
  retourMolettePossible = moletteRelachee();
  validationPossible = actionsRelachees();
  debut = millis();
  rafraichir = true;
}

// Les records sont conservés en RAM jusqu'à la remise à zéro ou l'arrêt.
void nouveauJoueur() {
  for (int i = 0; i < 4; i++) {
    records[i] = AUCUN;
  }
  selection = 0;
  toutEteindre();
  aller(MENU);
}

// En F1, on cherche le temps le plus court. Pour les autres jeux, on vise le maximum.
void terminer(Texte titre, unsigned int valeur, bool valide) {
  toutEteindre();
  score = valeur;
  bilan = titre;
  nouveauRecord = false;

  if (valide) {
    if (records[jeu] == AUCUN) {
      nouveauRecord = true;
    } else if (jeu == F1) {
      nouveauRecord = score < records[jeu];
    } else {
      nouveauRecord = score > records[jeu];
    }
    if (nouveauRecord) {
      records[jeu] = score;
    }
    tone(BUZZER, 784, 100);
  } else {
    tone(BUZZER, 147, 240);
  }
  aller(RESULTAT);
}

// Jeu 1 - Réflexes F1

// Un contact pris juste avant la limite peut encore être en train de rebondir.
bool contactEnAttente() {
  if (!validationPossible) {
    return false;
  }
  for (int i = 0; i < NB_TOUCHES; i++) {
    if (!peutValider(i) || !boutons[i].contactEnCours) {
      continue;
    }
    unsigned long reaction = boutons[i].premierContactUs - extinctionUs;
    // On accorde au contact en cours jusqu'à 50 ms pour se stabiliser.
    unsigned long attente = micros() - boutons[i].premierContactUs;
    if (reaction <= LIMITE_F1_US && attente < 50000UL) {
      return true;
    }
  }
  return false;
}

// Le chronomètre part à l'extinction des trois feux.
void jouerF1(int action) {
  if (etat == FEUX_F1) {
    if (action >= 0) {
      terminer(F("Faux depart !"), AUCUN, false);
      return;
    }
    unsigned long age = millis() - debut;
    if (nbFeux < 3 && age >= 650) {
      digitalWrite(FEUX[nbFeux], HIGH);
      nbFeux++;
      debut = millis();
    } else if (nbFeux == 3 && age >= attenteFeux) {
      for (int i = 0; i < 3; i++) {
        digitalWrite(FEUX[i], LOW);
      }
      extinctionUs = micros();
      etat = GO_F1;  // aucun transfert vers l'écran pendant la mesure
    }
    return;
  }

  if (action >= 0) {
    // Un appui commencé avant l'extinction peut être confirmé juste après.
    unsigned long instantAppui = boutons[action].appuiUs;
    long ecart = long(instantAppui - extinctionUs);
    if (ecart < 0) {
      terminer(F("Faux depart !"), AUCUN, false);
      return;
    }

    if ((unsigned long) ecart <= LIMITE_F1_US) {
      unsigned int tempsMs = (ecart + 500) / 1000;
      terminer(F("Temps de reaction"), tempsMs, true);
    } else {
      terminer(F("Trop lent !"), AUCUN, false);
    }
  } else if (micros() - extinctionUs > LIMITE_F1_US + ANTI_REBOND_US) {
    if (!contactEnAttente()) {
      terminer(F("Trop lent !"), AUCUN, false);
    }
  }
}

// Jeu 2 - Simon

// On conserve les couleurs précédentes et on en ajoute une seule.
void nouvelleMancheSimon() {
  int nouvelleCouleur = random(4);
  sequenceSimon[niveau] = nouvelleCouleur;
  niveau++;
  indexSimon = 0;
  ledAllumee = false;
  toutEteindre();
  aller(DEMO_SIMON);
}

// On laisse une pause entre les couleurs, même si deux LED identiques se suivent.
void montrerSequence() {
  unsigned long age = millis() - debut;
  unsigned long pause = 200;
  if (indexSimon == 0) {
    pause = 650;
  }
  int couleur = sequenceSimon[indexSimon];
  if (!ledAllumee && age >= pause) {
    digitalWrite(LED_SIMON[couleur], HIGH);
    tone(BUZZER, NOTES[couleur], 300);
    ledAllumee = true;
    debut = millis();
  } else if (ledAllumee && age >= 400) {
    digitalWrite(LED_SIMON[couleur], LOW);
    ledAllumee = false;
    debut = millis();
    indexSimon++;
    if (indexSimon == niveau) {
      indexSimon = 0;
      for (int c = 0; c < 4; c++) {
        couleurDisponible[c] = !boutonOccupe(ROUGE + c);
      }
      aller(SAISIE_SIMON);
    }
  }
}

// Une erreur au niveau 3 donne un score de 2.
void jouerSimon() {
  if (etat == DEMO_SIMON) {
    montrerSequence();
    return;
  }

  if (echoCouleur >= 0 && millis() - debutEcho >= 120) {
    digitalWrite(LED_SIMON[echoCouleur], LOW);
    echoCouleur = -1;
    if (indexSimon == niveau) {
      if (niveau == MAX_SIMON) {
        terminer(F("Sequence parfaite !"), niveau, true);
      } else {
        nouvelleMancheSimon();
      }
      return;
    }
  }
  if (indexSimon == niveau) {
    return;
  }

  // On cherche sur quelle couleur le joueur vient d'appuyer.
  int choix = -1;
  for (int c = 0; c < 4; c++) {
    int touche = ROUGE + c;
    if (!boutonOccupe(touche)) {
      couleurDisponible[c] = true;
    }
    if (!boutons[touche].appui || !couleurDisponible[c]) {
      continue;
    }
    if (choix >= 0) {
      terminer(F("Deux boutons !"), niveau - 1, niveau > 1);
      return;
    }
    choix = c;
  }

  if (choix < 0) {
    return;
  }
  if (choix != sequenceSimon[indexSimon]) {
    terminer(F("Erreur de sequence"), niveau - 1, niveau > 1);
    return;
  }
  if (echoCouleur >= 0) {
    digitalWrite(LED_SIMON[echoCouleur], LOW);
  }
  digitalWrite(LED_SIMON[choix], HIGH);
  tone(BUZZER, NOTES[choix], 100);
  echoCouleur = choix;
  debutEcho = millis();
  indexSimon++;
}

// Jeu 3 - Reproduction d'angle

// Chaque cran d'écart coûte 25 points, jusqu'à la limite de 9 degrés.
int scoreAngle(int cible, int joueur) {
  int ecart = abs(joueur - cible);
  if (ecart > TOLERANCE_ANGLE) {
    return 0;
  }

  int cransEcart = ecart / PAS_ANGLE;
  return 100 - 25 * cransEcart;
}

// L'aiguille n'est réglable qu'après les 1,65 s d'observation.
void jouerAngle(int crans, bool ok) {
  if (etat == MODELE_ANGLE) {
    if (millis() - debut >= DUREE_MODELE) {
      aller(SAISIE_ANGLE);
    }
    return;
  }
  if (crans != 0) {
    long angle = angleJoueur + long(crans) * PAS_ANGLE;
    angleJoueur = constrain(angle, 0L, 180L);
    rafraichir = true;
  }
  if (ok) {
    int points = scoreAngle(cibleAngle, angleJoueur);
    if (points > 0) {
      terminer(F("Angle reproduit"), points, true);
    } else {
      terminer(F("Hors tolerance"), 0, false);
    }
  }
}

// Jeu 4 - Timing parfait

// La cible rétrécit jusqu'à 9 pixels de large, bords compris.
void lancerJauge() {
  // On augmente la vitesse jusqu'à 40 réussites.
  int difficulte = min(serie, 40U);
  // Plus la série est longue, plus le trait traverse vite la jauge.
  int facteurVitesse = 10 + 3 * difficulte;
  dureeTraversee = 650 + 20000UL / facteurVitesse;
  rayonJauge = max(4, 22 - difficulte);
  cibleJauge = random(rayonJauge + 7, 94 - rayonJauge);
  positionJauge = 0;
  jaugeVisible = false;
  aller(JAUGE);
}

// Le cadre fait partie de la cible.
bool dansZoneTiming(int position) {
  return abs(position - cibleJauge) <= rayonJauge;
}

// On juge la position mémorisée au contact, même si le trait a avancé.
void jouerTiming(int action) {
  if (etat == TOUCHE_TIMING) {
    if (millis() - debut >= 500) {
      lancerJauge();
    }
    return;
  }

  if (action >= 0 && jaugeVisible) {
    positionJauge = boutons[action].positionAppui;
    if (!dansZoneTiming(positionJauge)) {
      terminer(F("Serie terminee"), serie, false);
      bool premierScore = recordAvantSerie == AUCUN;
      bool recordBattu = serie > recordAvantSerie;
      nouveauRecord = serie > 0 && (premierScore || recordBattu);
      return;
    }
    if (serie < AUCUN - 1) {
      serie++;
    }
    if (records[TIMING] == AUCUN || serie > records[TIMING]) {
      records[TIMING] = serie;
    }
    tone(BUZZER, 880, 80);
    aller(TOUCHE_TIMING);
    return;
  }

  // Pendant l'anti-rebond, on ne décale plus le trait.
  if (validationPossible && !actionsRelachees()) {
    return;
  }
  if (millis() - dernierDessin < 16) {
    return;
  }

  // Un aller-retour dure deux traversées. La jauge va de 0 à 100.
  unsigned long phase = (millis() - debut) % (2 * dureeTraversee);
  unsigned long trajet = phase;
  if (phase > dureeTraversee) {
    trajet = 2 * dureeTraversee - phase;
  }

  // On ramène le trajet à une position entre 0 et 100, avec un arrondi.
  unsigned long positionCalculee = trajet * 100 + dureeTraversee / 2;
  int prochaine = positionCalculee / dureeTraversee;
  if (prochaine != positionJauge) {
    positionJauge = prochaine;
    rafraichir = true;
  }
}

// Lancement d'une partie

// Chaque appel commence une partie complète.
void demarrer() {
  toutEteindre();
  switch (jeu) {
    case F1:
      nbFeux = 1;
      digitalWrite(FEUX[0], HIGH);
      attenteFeux = random(1000, 3001);
      aller(FEUX_F1);
      break;
    case SIMON:
      niveau = 0;
      nouvelleMancheSimon();
      break;
    case ANGLE: {
      // De 0 à 180° par pas de 3°, on a 61 positions possibles.
      int nbPositions = 180 / PAS_ANGLE + 1;
      int modele = random(nbPositions);
      // L'aiguille démarre à au moins dix crans de la cible.
      int decalage = random(10, nbPositions - 9);
      int depart = (modele + decalage) % nbPositions;
      cibleAngle = modele * PAS_ANGLE;
      angleJoueur = depart * PAS_ANGLE;
      aller(MODELE_ANGLE);
      break;
    }
    case TIMING:
      serie = 0;
      recordAvantSerie = records[TIMING];
      lancerJauge();
      break;
  }
}

// Écran OLED et démarrage

// Libellé des six choix du menu.
Texte nom(byte i) {
  switch (i) {
    case F1:
      return F("Reflexes F1");
    case SIMON:
      return F("Simon");
    case ANGLE:
      return F("Angle");
    case TIMING:
      return F("Timing");
    case 4:
      return F("Records");
    default:
      return F("Nouveau joueur");
  }
}

// Positionne le curseur avant d'écrire une chaîne conservée en mémoire flash.
void texte(int x, int y, Texte s) {
  oled.setCursor(x, y);
  oled.print(s);
}

// L'unité dépend du jeu. Deux tirets indiquent une tentative non valide.
void valeurScore(byte i, unsigned int v) {
  if (v == AUCUN) {
    oled.print(F("--"));
    return;
  }
  if (i == TIMING) {
    oled.print(F("x"));
    oled.print(v);
    return;
  }
  oled.print(v);
  if (i == F1) {
    oled.print(F(" ms"));
  }
  if (i == SIMON) {
    oled.print(F(" niv."));
  }
  if (i == ANGLE) {
    oled.print(F("/100"));
  }
}

// Le bandeau du haut affiche le jeu à gauche et l'étape à droite.
void entete(Texte gauche, Texte droite) {
  oled.drawBox(0, 0, 128, 12);
  oled.setDrawColor(0);
  texte(3, 10, gauche);
  texte(86, 10, droite);
  oled.setDrawColor(1);
}

// Un rappel des commandes reste visible sous le trait horizontal.
void pied(Texte s) {
  oled.drawHLine(0, 52, 128);
  texte(2, 63, s);
}

// Chaque pictogramme tient à gauche du nom du jeu.
void icone(byte i, byte x, byte y) {
  switch (i) {
    case F1:
      for (int k = 0; k < 3; k++) {
        oled.drawDisc(x + 1 + 4 * k, y + 4, 1);
      }
      break;
    case SIMON:
      for (int k = 0; k < 4; k++) {
        oled.drawBox(x + 5 * (k % 2), y + 5 * (k / 2), 3, 3);
      }
      break;
    case ANGLE:
      oled.drawHLine(x, y + 7, 10);
      oled.drawLine(x, y + 7, x + 7, y);
      break;
    case TIMING:
      oled.drawFrame(x, y + 2, 11, 5);
      oled.drawVLine(x + 6, y, 9);
      break;
    case 4:
      for (int k = 0; k < 3; k++) {
        oled.drawBox(x + 4 * k, y + 6 - 3 * k, 3, 2 + 3 * k);
      }
      break;
    default:
      oled.drawHLine(x + 1, y + 4, 9);
      oled.drawVLine(x + 5, y, 9);
  }
}

// La même manette apparaît au démarrage et en haut du menu.
void manette(byte x, byte y) {
  oled.drawFrame(x + 1, y + 1, 16, 7);
  oled.drawBox(x, y + 4, 3, 5);
  oled.drawBox(x + 15, y + 4, 3, 5);
  oled.drawHLine(x + 4, y + 4, 5);
  oled.drawVLine(x + 6, y + 2, 5);
  oled.drawPixel(x + 11, y + 5);
  oled.drawPixel(x + 14, y + 3);
}

// Les trois tableaux suivent le même ordre. Les temps sont en ms.
void jouerJingle(int age) {
  static const int debutNote[] = {0, 160, 320, 560, 720, 880, 1120, 1360};
  static const int duree[] = {120, 120, 200, 110, 110, 200, 150, 340};
  static const int frequence[] = {523, 659, 784, 659, 784, 988, 784, 1047};
  static int note = 0;

  while (note < 8 && age >= debutNote[note]) {
    int fin = debutNote[note] + duree[note];
    if (age < fin) {
      tone(BUZZER, frequence[note], fin - age);
    }
    note++;
  }
}

// La barre et le jingle utilisent le même chronomètre.
void animerIntro() {
  unsigned long age = millis() - debut;
  if (age >= DUREE_INTRO) {
    noTone(BUZZER);
    aller(MENU);
    return;
  }
  jouerJingle(age);
  byte image = age / 80;
  if (image != imageIntro) {
    imageIntro = image;
    rafraichir = true;
  }
}

// La barre progresse de quatre pixels par image.
void dessinerIntro() {
  byte largeur = 4 + imageIntro * 4;
  manette(55, 10);
  texte(46, 34, F("FUNBOX"));
  oled.drawFrame(15, 44, 98, 7);
  oled.drawBox(17, 46, largeur, 3);
  int avance = min(imageIntro * 3, 36);
  oled.drawHLine(2 + avance, 30, 5);
  oled.drawHLine(121 - avance, 30, 5);
}

// Le menu affiche trois lignes à la fois.
void menu() {
  entete(F("FUNBOX"), F(""));
  oled.setDrawColor(0);
  manette(106, 1);
  oled.setDrawColor(1);
  int premier = 0;
  if (selection >= 3) {
    premier = 3;
  }
  for (int j = 0; j < 3; j++) {
    int i = premier + j;
    int y = 13 + 13 * j;
    if (i == selection) {
      oled.drawBox(0, y, 123, 12);
      oled.setDrawColor(0);
    }
    icone(i, 4, y + 2);
    texte(21, y + 10, nom(i));
    oled.setDrawColor(1);
  }
  oled.drawVLine(126, 14, 36);
  oled.drawBox(124, 14 + premier * 6, 4, 18);
  pied(F("Tourne / clic : choix"));
}

// Chaque jeu tient sur trois lignes de consignes.
void regles() {
  entete(nom(jeu), F("REGLES"));
  switch (jeu) {
    case F1:
      texte(2, 24, F("Attends l'extinction."));
      texte(2, 36, F("Appuie des le depart."));
      texte(2, 48, F("Rouge : quitter"));
      break;
    case SIMON:
      texte(2, 24, F("Observe les couleurs."));
      texte(2, 36, F("Rejoue-les en ordre."));
      texte(2, 48, F("En jeu: clic = menu"));
      break;
    case ANGLE:
      texte(2, 24, F("Memorise l'aiguille."));
      texte(2, 36, F("Ecart max. 9 deg."));
      texte(2, 48, F("Molette ou jaune: OK"));
      break;
    case TIMING:
      texte(2, 24, F("Vise le petit cadre."));
      texte(2, 36, F("Enchaine les succes."));
      texte(2, 48, F("Rouge : quitter"));
      break;
  }
  if (jeu == SIMON) {
    pied(F("Rouge:menu Autre:OK"));
  } else {
    pied(F("Clic/jaune : suite"));
  }
}

// Le même demi-cercle sert à montrer la cible et la réponse du joueur.
void aiguille(byte angle) {
  // On évite de recalculer les sinus à chaque rafraîchissement.
  // Chaque valeur correspond à 27 * sin(angle), de 0 à 90° par pas de 3°.
  static const byte sinus[] = {
    0, 1, 3, 4, 6, 7, 8, 10, 11, 12, 14, 15, 16, 17, 18, 19,
    20, 21, 22, 23, 23, 24, 25, 25, 26, 26, 26, 27, 27, 27, 27
  };

  // Le centre du demi-cercle est (64, 48) et son rayon vaut 27 pixels.
  // À droite de 90°, on reprend la même hauteur par symétrie.
  int cran = angle / PAS_ANGLE;
  if (angle > 90) {
    cran = (180 - angle) / PAS_ANGLE;
  }

  int x = 64 - sinus[30 - cran];
  if (angle > 90) {
    x = 64 + sinus[30 - cran];
  }
  int y = 48 - sinus[cran];

  oled.drawCircle(64, 48, 27, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
  oled.drawHLine(37, 48, 55);
  oled.drawLine(64, 48, x, y);
  oled.drawDisc(64, 48, 2);

  texte(19, 49, F("0"));
  texte(96, 49, F("180"));
}

// Les coordonnées sont données en pixels depuis le coin supérieur gauche.
void dessiner() {
  if (etat == INTRO) {
    dessinerIntro();
  } else if (etat == MENU) {
    menu();
  } else if (etat == REGLES) {
    regles();
  } else if (etat == NOUVEAU) {
    entete(F("Nouveau joueur"), F(""));
    texte(2, 28, F("Effacer les records"));
    texte(2, 41, F("de ce joueur ?"));
    pied(F("Clic: oui  Rouge: non"));
  } else if (etat == RECORDS) {
    entete(F("Records"), F("JOUEUR"));
    for (int i = 0; i < 4; i++) {
      texte(2, 21 + 10 * i, nom(i));
      oled.setCursor(79, 21 + 10 * i);
      valeurScore(i, records[i]);
    }
    pied(F("Rouge / BACK : menu"));
  } else if (etat == PRET) {
    entete(nom(jeu), F("DEPART"));
    icone(jeu, 12, 27);
    texte(34, 36, F("Pret a jouer ?"));
    if (jeu == SIMON) {
      pied(F("Rouge:menu Autre:jeu"));
    } else {
      pied(F("Clic/jaune : jouer"));
    }
  } else if (etat == FEUX_F1 || etat == GO_F1) {
    entete(nom(jeu), F("PISTE"));
    texte(3, 30, F("Regarde les feux."));
    pied(F("Rouge:menu Autres:GO"));
  } else if (etat == DEMO_SIMON || etat == SAISIE_SIMON) {
    entete(nom(jeu), F("MEMO"));
    texte(3, 28, F("Niveau "));
    oled.print(niveau);
    if (etat == DEMO_SIMON) {
      texte(3, 44, F("Observe les LED..."));
    } else {
      texte(3, 44, F("Rejoue la sequence !"));
    }
    pied(F("Clic molette : menu"));
  } else if (etat == MODELE_ANGLE) {
    entete(nom(jeu), F("MODELE"));
    aiguille(cibleAngle);
    pied(F("Memorise la position"));
  } else if (etat == SAISIE_ANGLE) {
    entete(nom(jeu), F("A TOI"));
    aiguille(angleJoueur);
    pied(F("Clic: OK  Rouge: menu"));
  } else if (etat == JAUGE || etat == TOUCHE_TIMING) {
    entete(nom(jeu), F("JAUGE"));
    if (etat == JAUGE) {
      texte(3, 26, F("Serie : "));
    } else {
      texte(3, 26, F("Touche ! x"));
    }
    oled.print(serie);
    oled.drawFrame(11, 31, 103, 10);
    oled.drawFrame(12 + cibleJauge - rayonJauge, 32, rayonJauge * 2 + 1, 8);
    oled.drawPixel(12 + cibleJauge, 35);
    oled.drawVLine(12 + positionJauge, 32, 8);
    pied(F("Rouge:menu Autres:OK"));
  } else if (etat == RESULTAT) {
    entete(nom(jeu), F("SCORE"));
    texte(2, 21, bilan);
    texte(2, 31, F("Score : "));
    valeurScore(jeu, score);
    if (nouveauRecord) {
      texte(2, 41, F("Record ! "));
    } else {
      texte(2, 41, F("Record : "));
    }
    valeurScore(jeu, records[jeu]);
    if (jeu == ANGLE) {
      texte(2, 51, F("Ecart : "));
      oled.print(abs(cibleAngle - angleJoueur));
      oled.print(F(" deg"));
    }
    if (jeu == SIMON) {
      pied(F("Rouge:menu Autre:OK"));
    } else {
      pied(F("Clic:rejeu Rouge:menu"));
    }
  }
}

// Le mode page envoie 8 lignes à la fois. Le trait de Timing tient entièrement
// sur la page 4 (lignes 32 à 39). On relit les boutons avant et après son envoi.
void afficher() {
  // Si le module ne répond plus, on lui laisse 250 ms avant de réessayer.
  if (repriseEcran && millis() - dernierePanne < 250) {
    return;
  }
  if (repriseEcran) {
    oled.begin();
    oled.setFont(u8g2_font_6x10_tf);
    repriseEcran = false;
  }
  rafraichir = false;
  oled.firstPage();
  byte page = 0;
  bool suite;
  do {
    const bool pageJauge = etat == JAUGE && page == 4;
    const byte anciennePosition = positionVisible;
    if (pageJauge) {
      lireBoutons(positionVisible);
      if (jaugeVisible && validationPossible && !actionsRelachees()) {
        positionJauge = anciennePosition;
      }
    }
    dessiner();
    suite = oled.nextPage();
    if (Wire.getWireTimeoutFlag()) {
      Wire.clearWireTimeoutFlag();
      jaugeVisible = false;
      dernierePanne = millis();
      repriseEcran = true;
      rafraichir = true;
      return;
    }
    if (pageJauge) {
      // Pendant le transfert, on accepte les deux positions visibles.
      byte auContact = positionJauge;
      if (jaugeVisible && dansZoneTiming(anciennePosition)) {
        auContact = anciennePosition;
      }
      positionVisible = positionJauge;
      jaugeVisible = true;
      lireBoutons(auContact);
    } else {
      lireBoutons(positionVisible);
    }
    page++;
  } while (suite);
  dernierDessin = millis();
}

// Menu et déroulement de la partie

// Les six choix du menu défilent en boucle, dans les deux sens.
void choisirJeu(int crans, bool valider) {
  if (crans != 0) {
    // Après le dernier choix on revient au premier, et inversement.
    int choix = selection + crans;
    while (choix < 0) {
      choix += 6;
    }
    selection = choix % 6;
    rafraichir = true;
  }
  if (!valider) {
    return;
  }

  if (selection == 5) {
    aller(NOUVEAU);
  } else if (selection == 4) {
    aller(RECORDS);
  } else {
    jeu = selection;
    aller(REGLES);
  }
}

// On ne traite que l'écran en cours, puis on rend la main à loop().
void avancer(int crans, int action) {
  bool ok = action >= 0;
  switch (etat) {
    case INTRO:
      animerIntro();
      break;
    case MENU:
      choisirJeu(crans, ok);
      break;
    case RECORDS:
      if (ok) {
        aller(MENU);
      }
      break;
    case NOUVEAU:
      if (ok) {
        nouveauJoueur();
      }
      break;
    case RESULTAT:
      if (ok) {
        aller(REGLES);
      }
      break;
    case REGLES:
      if (ok) {
        aller(PRET);
      }
      break;
    case PRET:
      if (ok) {
        demarrer();
      }
      break;
    case FEUX_F1:
    case GO_F1:
      jouerF1(action);
      break;
    case DEMO_SIMON:
    case SAISIE_SIMON:
      jouerSimon();
      break;
    case MODELE_ANGLE:
    case SAISIE_ANGLE:
      jouerAngle(crans, ok);
      break;
    case JAUGE:
    case TOUCHE_TIMING:
      jouerTiming(action);
      break;
  }
}

// Programme principal

// Le module possède ses propres résistances de rappel. Pour les quatre
// boutons de jeu, on active celles de l'Arduino.
void setup() {
  pinMode(BUZZER, OUTPUT);
  for (int i = 0; i < 3; i++) {
    pinMode(FEUX[i], OUTPUT);
  }
  for (int i = 0; i < 4; i++) {
    pinMode(LED_SIMON[i], OUTPUT);
  }
  toutEteindre();

  for (int i = 0; i < NB_TOUCHES; i++) {
    if (i < ROUGE) {
      pinMode(BROCHES[i], INPUT);
    } else {
      pinMode(BROCHES[i], INPUT_PULLUP);
    }
    boutons[i].brut = digitalRead(BROCHES[i]) == LOW;
    boutons[i].stable = boutons[i].brut;
  }

  pinMode(TRA, INPUT);
  pinMode(TRB, INPUT);
  ancienA = digitalRead(TRA);
  ancienB = digitalRead(TRB);
  attachInterrupt(digitalPinToInterrupt(TRA), lireMolette, CHANGE);
  attachInterrupt(digitalPinToInterrupt(TRB), lireMolette, CHANGE);

  oled.setI2CAddress(0x3C * 2);  // U8g2 attend l'adresse sur 8 bits
  Wire.setWireTimeout(25000UL, true);
  oled.begin();
  oled.setFont(u8g2_font_6x10_tf);
  nouveauJoueur();
  aller(INTRO);
}

void loop() {
  lireBoutons(positionVisible);
  int crans = lireCrans();
  int action = lireAction();

  // Le délai avant le premier clic varie à chaque mise sous tension.
  if (action >= 0 && !hasardInitialise) {
    randomSeed(micros());
    hasardInitialise = true;
  }

  // Le retour au menu est prioritaire sur les autres touches.
  if (etat != INTRO && retourDemande()) {
    toutEteindre();
    aller(MENU);
  } else {
    avancer(crans, action);
  }

  // On a traité ces appuis. Ceux détectés dans afficher() attendront le tour suivant.
  for (int i = 0; i < NB_TOUCHES; i++) {
    boutons[i].appui = false;
  }
  if (rafraichir) {
    afficher();
  }
}
