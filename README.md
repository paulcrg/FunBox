<p align="center">
  <img src="docs/images/funbox.png" alt="FunBox" width="100%">
</p>

<p align="center">
  <strong>Quatre mini-jeux sur Arduino Uno R3</strong><br>
  Paul Crémoux Guiblain et Philippe Lecoq - ESEO Dijon
</p>

<p align="center">
  <a href="code/FunBox/FunBox.ino"><strong>Ouvrir le code source</strong></a> -
  <a href="docs/images/cablage.png">Voir le schéma de câblage</a>
</p>

La FunBox est une console en bois qui regroupe quatre mini-jeux. Tourne la molette pour choisir un jeu et appuie dessus pour valider.

## Charger le programme

1. Décompresse l'archive et ouvre [FunBox.ino](code/FunBox/FunBox.ino) dans l'IDE Arduino. Garde le fichier dans son dossier `FunBox`.
2. Installe **U8g2** d'Oliver Kraus depuis le gestionnaire de bibliothèques.
3. **Hors tension, débranche le buzzer de D1/TX.** Cette broche sert aussi au téléversement.
4. Branche la carte, sélectionne **Arduino Uno** et le port correspondant, puis clique sur **Téléverser**. Coupe l'alimentation avant de rebrancher le buzzer.

## Retrouver un jeu dans le code

Tout le programme tient dans un fichier. À la fin, `loop()` lit les commandes, puis `avancer()` appelle la fonction correspondant à l'étape en cours.

| Jeu | Fonction | But |
| --- | --- | --- |
| Réflexes F1 | `jouerF1()` | Appuyer sur jaune dès que les trois feux s'éteignent. |
| Simon | `jouerSimon()` | Reproduire la suite de couleurs avec les quatre boutons. |
| Reproduction d'angle | `jouerAngle()` | Mémoriser l'angle, puis replacer l'aiguille avec la molette. |
| Timing parfait | `jouerTiming()` | Appuyer sur jaune au passage du trait dans le cadre. Les bords comptent. |

La fonction `lireBouton()` attend **12 ms de stabilité** pour valider un appui. Elle garde l'heure du premier contact pour la F1 et la position du trait à cet instant pour le Timing.

<details>
<summary>Broches de l'Arduino Uno R3</summary>

| Composant | Broches |
| --- | --- |
| Écran OLED SH1106, 128 x 64 | A4 (SDA) et A5 (SCL), adresse I2C `0x3C` |
| Encodeur et touches du module | D2 et D3 pour la rotation, D4 pour CONFIRM, D5 pour le clic, D6 pour BACK |
| Feux de F1 | D7, D8 et D9 |
| LED du Simon | D10 rouge, D11 jaune, D12 verte, D13 bleue |
| Boutons | A0 jaune, A1 vert, A2 bleu, A3 rouge |
| Buzzer | D1/TX |

Chaque LED a une résistance de 330 ohms en série. Les boutons de couleur relient leur entrée à la masse quand on appuie. On utilise les résistances de rappel internes de l'Arduino avec `INPUT_PULLUP`.

</details>
