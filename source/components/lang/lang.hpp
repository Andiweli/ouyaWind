#pragma once
// The menus' language: the console's (Android's setting), whatever language the game's data is in. Morrowind's own words
// are used while both are the same; else, and for what this port added, the words are those of german.cpp, or English.
// Without a console's language (the Vita, the PC build) all is as it was: Morrowind's words, and English for the rest.
#include <initializer_list>
#include <string>
#include <unordered_map>

typedef std::unordered_map<std::string, std::string> GmstTexts;

void langSystem(const char* iso);              // "de", "en", "fr" ...: before anything is drawn
void langData(const GmstTexts& gmst);          // the game's words, once they are read
void gameWordsRead(const char* dataDir);       // ... now, before the rest of the game (mwworld/esmstore.cpp)
bool langWanted();                             // the console has a language
bool langKnown();                              // ... they were
bool langDataWords();                          // Morrowind's own words are in the menus' language

bool langOwn();                                // they are English or German by the console: whole sentences of this port's

const char* tr(const char* english);           // a text of this port's, or the English of one of Morrowind's
std::string tr(const std::string& english);
std::string trf(const char* english, std::initializer_list<std::string> with);     // ... with %1, %2 put in

struct LangText { const char* english; const char* text; };
extern const LangText kGerman[];
extern const int kGermanCount;
