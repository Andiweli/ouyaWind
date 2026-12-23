#include "components/lang/lang.hpp"

#include <cstring>

#include "components/debug/debuglog.hpp"

namespace
{
enum Lang { NONE, ENGLISH, GERMAN, OTHER };   // OTHER: one only the game's data has words of
std::string s_system, s_data;                  // "de" ...; empty: not known
Lang s_lang = NONE;
std::unordered_map<std::string, std::string> s_words;     // by the English text

// Morrowind's words for texts of this port's: all there is in a language without a table here
const LangText kMorrowind[] = { { "New game", "snewgame" }, { "Load game", "sloadgame" }, { "Quit", "sexitgame" },
	{ "Return to game", "sreturntogame" }, { "Quick save", "squicksavexbox" }, { "Options", "soptions" }, { "On", "son" }, { "Off", "soff" },
	{ "Game", "sprefs" }, { "Picture", "svideo" }, { "Magic", "smagic" }, { "Character", "sstats" }, { "Gold", "sgold" },
	{ "Recharge", "srechargeenchantment" }, { "Cancel", "scancel" }, { "Close", "sclose" }, { "Back", "sback" } };

// Whose words these are, by their "Yes"
std::string languageOf(const GmstTexts& gmst)
{
	auto yes = gmst.find("syes");
	if (yes == gmst.end())
		return "";
	static const LangText kYes[] = { { "Yes", "en" }, { "Ja", "de" }, { "Oui", "fr" }, { "S\xc3\xad", "es" }, { "S\xc3\xac", "it" },
		{ "Tak", "pl" }, { "\xd0\x94\xd0\xb0", "ru" }, { "Igen", "hu" }, { "Ano", "cs" } };
	for (auto& y : kYes)
		if (yes->second == y.english)
			return y.text;
	return "";
}

void choose()
{
	s_words.clear();
	s_lang = s_system.empty() ? NONE : s_system == "de" ? GERMAN : s_system == "en" || s_system != s_data ? ENGLISH : OTHER;
	if (s_lang == GERMAN)
		for (int i = 0; i < kGermanCount; i++)
			s_words[kGerman[i].english] = kGerman[i].text;
}
}

void langSystem(const char* iso)
{
	s_system = iso ? iso : "";
	choose();
	logf("language: the console's is %s", s_system.c_str());
}

void langData(const GmstTexts& gmst)
{
	if (langKnown() || gmst.empty())           // (one game's data for as long as this runs)
		return;
	s_data = languageOf(gmst);
	if (s_data.empty())
		s_data = "?";
	choose();
	if (s_lang == OTHER)
		for (auto& m : kMorrowind)
		{
			auto it = gmst.find(m.text);
			if (it != gmst.end() && !it->second.empty())
				s_words[m.english] = it->second;
		}
	logf("language: the game's data is %s, the menus are %s", s_data.c_str(), s_lang == GERMAN ? "de" : s_lang == ENGLISH ? "en" : s_data.c_str());
}

bool langWanted() { return !s_system.empty(); }
bool langKnown() { return !s_data.empty(); }

bool langOwn() { return s_lang == ENGLISH || s_lang == GERMAN; }

bool langDataWords() { return s_lang == NONE || s_lang == OTHER || (s_lang == GERMAN ? s_data == "de" : s_data == "en"); }

const char* tr(const char* english)
{
	if (s_words.empty())
		return english;
	auto it = s_words.find(english);
	return it == s_words.end() ? english : it->second.c_str();
}

std::string tr(const std::string& english) { return tr(english.c_str()); }

std::string trf(const char* english, std::initializer_list<std::string> with)
{
	std::string out;
	for (const char* p = tr(english); *p; p++)
		if (*p == '%' && p[1] >= '1' && p[1] < '1' + (int)with.size())
			out += with.begin()[*++p - '1'];
		else
			out += *p;
	return out;
}
