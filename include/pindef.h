#ifndef PIN_DEF_H
#define PIN_DEF_H


  #define TFT_CS   5
  #define TFT_DC   27
  #define TFT_RST  26
  #define TFT_BL   14

  #define RTC_SDA  21
  #define RTC_SCL  22

  #define relai_1 16
  #define relai_2 17
  #define relai_3 25

  #define led_verte 32
  #define led_rouge 33
  #define led_jaune 2
  #define led_bleu  13

  #define btn_1 34
  #define btn_2 35
  #define btn_3 36

  #define buzzer 4

  const int pins[] = {led_verte, led_rouge, led_jaune, led_bleu, buzzer};

#endif