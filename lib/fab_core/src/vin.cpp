#include "vin.h"
#include <ctype.h>
#include <string.h>

void vin_normalize(const char* in, char out[18]) {
  int o = 0;
  for (; *in && o < 17; in++) {
    char c = (char)toupper((unsigned char)*in);
    if (!isalnum((unsigned char)c) || c == 'I' || c == 'O' || c == 'Q') continue;
    out[o++] = c;
  }
  out[o] = 0;
}

static int translit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  static const char* letters = "ABCDEFGHJKLMNPRSTUVWXYZ";
  static const int values[] = {1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 5, 7, 9, 2, 3, 4, 5, 6, 7, 8, 9};
  const char* p = strchr(letters, c);
  return p ? values[p - letters] : -1;
}

char vin_check_digit(const char* vin) {
  static const int w[17] = {8, 7, 6, 5, 4, 3, 2, 10, 0, 9, 8, 7, 6, 5, 4, 3, 2};
  int sum = 0;
  for (int i = 0; i < 17; i++) {
    int v = translit(vin[i]);
    if (v < 0) return '?';
    sum += v * w[i];
  }
  int r = sum % 11;
  return r == 10 ? 'X' : (char)('0' + r);
}

static uint16_t model_year(char code, char pos7) {
  static const char* seq = "ABCDEFGHJKLMNPRSTVWXY123456789";  // 30-year cycle
  const char* p = strchr(seq, code);
  if (!p) return 0;
  int idx = (int)(p - seq);
  // Position 7 numeric => 1980-2009 cycle, alphabetic => 2010-2039 (North American rule).
  bool newCycle = isalpha((unsigned char)pos7) != 0;
  return (uint16_t)((newCycle ? 2010 : 1980) + idx);
}

struct Wmi { const char* wmi; const char* make; const char* region; };
static const Wmi kWmi[] = {
    {"1FA", "Ford", "USA"}, {"1FB", "Ford", "USA"}, {"1FC", "Ford", "USA"}, {"1FD", "Ford", "USA"},
    {"1FM", "Ford", "USA"}, {"1FT", "Ford", "USA"}, {"1F6", "Ford", "USA"}, {"1FV", "Ford", "USA"},
    {"1ZV", "Ford", "USA"}, {"1LN", "Lincoln", "USA"}, {"1L1", "Lincoln", "USA"}, {"1ME", "Mercury", "USA"},
    {"2FA", "Ford", "Canada"}, {"2FM", "Ford", "Canada"}, {"2FT", "Ford", "Canada"}, {"2LM", "Lincoln", "Canada"},
    {"2LN", "Lincoln", "Canada"}, {"2ME", "Mercury", "Canada"}, {"3FA", "Ford", "Mexico"}, {"3FE", "Ford", "Mexico"},
    {"3FM", "Ford", "Mexico"}, {"3FT", "Ford", "Mexico"}, {"3LN", "Lincoln", "Mexico"}, {"3ME", "Mercury", "Mexico"},
    {"4F2", "Ford", "USA"}, {"4M2", "Mercury", "USA"}, {"5LM", "Lincoln", "USA"}, {"5L1", "Lincoln", "USA"},
    {"WF0", "Ford", "Germany"}, {"WF1", "Ford", "Germany"}, {"NM0", "Ford", "Turkey"}, {"MAJ", "Ford", "India"},
    {"MNA", "Ford", "Thailand"}, {"MNB", "Ford", "Thailand"}, {"6FP", "Ford", "Australia"}, {"9BF", "Ford", "Brazil"},
    {"8AF", "Ford", "Argentina"}, {"SFA", "Ford", "UK"}, {"VS6", "Ford", "Spain"}, {"LVS", "Ford", "China"},
    {"AFA", "Ford", "South Africa"},
};

VinInfo vin_decode(const char* vin) {
  VinInfo info;
  if (strlen(vin) != 17) return info;
  for (int i = 0; i < 17; i++)
    if (translit(vin[i]) < 0) return info;
  info.lengthOk = true;
  info.northAmerica = vin[0] >= '1' && vin[0] <= '5';
  info.checkDigitOk = vin_check_digit(vin) == vin[8];
  info.year = model_year(vin[9], info.northAmerica ? vin[6] : 'A');
  for (const Wmi& w : kWmi) {
    if (strncmp(vin, w.wmi, 3) == 0) {
      info.make = w.make;
      info.region = w.region;
      info.isFordFamily = true;
      break;
    }
  }
  return info;
}
