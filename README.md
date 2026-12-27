<p align="center">
  <img src="docs/images/funbox.png" alt="FunBox" width="100%">
</p>

<p align="center">
  <strong>Mini console de jeux sur Arduino</strong><br>
  Paul Crémoux Guiblain et Philippe Lecoq - ESEO Dijon
</p>

<p align="center">
  <a href="code/FunBox/FunBox.ino"><strong>Code source</strong></a> |
  <a href="docs/images/cablage.png">Schéma de câblage</a> |
  <a href="docs/Notice\_FunBox.pdf">Notice</a> |
  <a href="docs/FunBox\_Guide\_de\_jeu.pdf">Guide de jeu</a> |
  <a href="docs/Affiche\_FunBox\_A4.pdf">Affiche A4</a>
</p>

Réalisée en binôme à l'ESEO Dijon, FunBox réunit quatre mini-jeux dans un boîtier en bois. Ce projet de deuxième année de cycle préparatoire intégré associe la conception du boîtier, le câblage des composants et la programmation en C++ sur Arduino.

Les quatre jeux partagent les mêmes commandes. L'encodeur rotatif sert à parcourir les menus et à régler l'angle de l'aiguille. Les quatre boutons de couleur permettent de reproduire une séquence ou de chronométrer une réaction. L'écran OLED, les sept LED et le buzzer indiquent les étapes de la partie.

## Jeux

|Jeu|Principe|Meilleur résultat|
|-|-|-|
|Réflexes F1|Réagir à l'extinction des trois feux de départ.|Temps de réaction le plus court, en millisecondes|
|Simon|Reproduire une séquence de couleurs qui s'allonge à chaque manche.|Dernier niveau réussi, jusqu'à 64|
|Reproduction d'angle|Mémoriser la position d'une aiguille et la retrouver à l'aide de l'encodeur.|Score de précision sur 100|
|Timing parfait|Arrêter un trait mobile dans une cible de plus en plus étroite.|Nombre de réussites consécutives|

## Fonctionnement du programme

Le fichier [FunBox.ino](code/FunBox/FunBox.ino) regroupe le menu, les jeux et la gestion des scores. Une **machine à états** organise le déroulement des parties. À chaque passage dans `loop()`, le programme lit les commandes puis appelle `avancer()` pour traiter l'étape en cours. En F1, il peut ainsi détecter un faux départ pendant l'allumage progressif des feux.

La fonction `lireBouton()` valide un appui après **12 ms de stabilité** pour filtrer les rebonds du contact. Elle mémorise dès le premier contact l'heure de l'appui et la position du trait à l'écran. Ce délai de validation ne s'ajoute donc pas au temps de réaction en F1 et ne décale pas la position retenue dans Timing parfait.

## Installation

1. Décompresser l'archive et ouvrir [FunBox.ino](code/FunBox/FunBox.ino) dans l'IDE Arduino en conservant le dossier `FunBox`.
2. Installer la bibliothèque **U8g2** d'Oliver Kraus depuis le gestionnaire de bibliothèques.
3. **Débrancher le buzzer de D1/TX, carte hors tension.** Cette broche sert également au téléversement.
4. Connecter la carte, sélectionner **Arduino Uno** et le port correspondant, puis téléverser le programme.
5. Couper l'alimentation avant de rebrancher le buzzer.

<details>
<summary>Brochage de l'Arduino Uno R3</summary>

|Composant|Broches|
|-|-|
|Écran OLED SH1106, 128 x 64 pixels|A4 (SDA) et A5 (SCL), adresse I2C `0x3C`|
|Encodeur rotatif|D2 et D3 pour la rotation, D5 pour le clic|
|Touches du module|D4 pour CONFIRM, D6 pour BACK|
|Feux de départ|D7, D8 et D9|
|LED du Simon|D10 rouge, D11 jaune, D12 verte, D13 bleue|
|Boutons de jeu|A0 jaune, A1 vert, A2 bleu, A3 rouge|
|Buzzer|D1/TX|

Chaque LED dispose d'une résistance de 330 ohms en série. Les quatre boutons de jeu utilisent les résistances de rappel internes de l'Arduino (`INPUT\_PULLUP`). Un appui relie l'entrée à la masse.

</details>

