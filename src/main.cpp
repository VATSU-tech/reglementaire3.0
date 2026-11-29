
  #include <Wire.h>
  #include <RTClib.h>
  #include <SPI.h>
  #include <Adafruit_GFX.h>
  #include <Adafruit_ST7735.h>

  #define TFT_CS   5
  #define TFT_DC   27
  #define TFT_RST  26
  #define TFT_BL   14

  #define RTC_SDA  21
  #define RTC_SCL  22

  RTC_DS1307 rtc;
  Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);

  unsigned long tempsPrecedent = 0;
  const unsigned long intervalle = 250;

  DateTime maintenant;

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
    tft.print("REGLEMENTAIRE");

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

  // ------------------------------------------------
  // SETUP
  // ------------------------------------------------

  void setup()
  {
    Serial.begin(115200);

    // Retroeclairage
    initialiserRetroEclairage();

    // RTC : SDA = GPIO 21, SCL = GPIO 22
    Wire.begin(RTC_SDA, RTC_SCL);

    if (!rtc.begin())
    {
      Serial.println("Erreur : RTC DS1307 introuvable !");
      while (true)
      {
        delay(10);
      }
    }

    // Initialisation SPI
    SPI.begin(18, -1, 23, TFT_CS);

    // Initialisation TFT
    tft.initR(INITR_BLACKTAB);
    tft.setRotation(1);

    // Dessiner l'interface une seule fois
    afficherInterface();

    // Premiere lecture de l'heure
    maintenant = rtc.now();

    actualiserDate();
    actualiserHeure();
  }

  // ------------------------------------------------
  // LOOP
  // ------------------------------------------------

  void loop()
  {
    unsigned long tempsActuel = millis();

    if (tempsActuel - tempsPrecedent >= intervalle)
    {
      tempsPrecedent = tempsActuel;

      maintenant = rtc.now();

      // Actualiser la date uniquement au changement de jour
      static int dernierJour = -1;

      if (maintenant.day() != dernierJour)
      {
        actualiserDate();
        dernierJour = maintenant.day();
      }

      // Actualiser l'heure
      actualiserHeure();
    }
  }

