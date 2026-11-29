#include "TFT_screen.h"
#include "pindef.h"
  #include <SPI.h>
  #include <Adafruit_GFX.h>
  #include <Adafruit_ST7735.h>
// #include "pindef.h"
  void initialiserRetroEclairage()
  { pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);
  }
// INITIALISATION DE L'INTERFACE GRAPHIQUE
  void afficherInterface()
  { tft.fillScreen(ST77XX_BLACK);
    // Titre
    tft.setTextSize(1);
    tft.setTextColor(ST77XX_CYAN);
    tft.setCursor(25, 10);
    tft.print("REGLEMENTAIRE VATSU");

    // Ligne de separation
    tft.drawLine(5, 25, 155, 25, ST77XX_WHITE);

    // Libelle de la date
    tft.setTextColor(ST77XX_WHITE);
    tft.setCursor(8, 40);
    tft.print("DATE :");

    // Libelle de l'heure
    tft.setCursor(8, 75);
    tft.print("HEURE :");

    // Etat du RTC
    tft.setTextColor(ST77XX_GREEN);
    tft.setCursor(85, 115);
    tft.print("RTC OK");
  }

  // ------------------------------------------------
  // ACTUALISATION DE LA DATE
  // ------------------------------------------------

  void actualiserDate()
  {
    char dateTexte[11];

    sprintf(dateTexte, "%02d/%02d/%04d",
            maintenant.day(),
            maintenant.month(),
            maintenant.year());

    // Effacer uniquement la zone de la date
    tft.fillRect(8, 52, 145, 15, ST77XX_BLACK);

    tft.setTextSize(1);
    tft.setTextColor(ST77XX_YELLOW);
    tft.setCursor(8, 55);
    tft.print(dateTexte);
  }

  // ------------------------------------------------
  // ACTUALISATION DE L'HEURE
  // ------------------------------------------------

  void actualiserHeure()
  {
    char heureTexte[9];

    sprintf(heureTexte, "%02d:%02d:%02d",
            maintenant.hour(),
            maintenant.minute(),
            maintenant.second());

    // Effacer uniquement la zone de l'heure
    tft.fillRect(8, 87, 145, 20, ST77XX_BLACK);

    tft.setTextSize(2);
    tft.setTextColor(ST77XX_GREEN);
    tft.setCursor(8, 88);
    tft.print(heureTexte);
  }