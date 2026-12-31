#pragma once

// What each version should have on its map, for the test match (spawncheck.h). This list is data: correct a line when a test or the real
// game shows that it's wrong. To try a correction without a new build, put the corrected line into %TEMP%\FishMP\test-seasons.txt; lines
// there count before these.
//
//   check | from - to | want, maybe or none | least number | why, or where it comes from
//
//   want:  missing means the check fails.
//   maybe: we aren't sure. What is found gets reported, and missing is only a skip.
//   none:  finding one means the check fails.
//
// Both versions belong to the range. The later line counts if two fit. No line means maybe. Lines that start with # are remarks.
//
// The facts are from the wikis fortnite.weirdgloop.org and fortnite.fandom.com (19.00 to 24.40: the update lists of their season pages),
// Epic's patch notes, news of the time, and FISH, who played Chapters 1 and 4.
// Numbers in the last column aren't checked, because most sources only count places.

#include "reboot.h"
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace TestSeasons
{
	enum EWant { Maybe, Want, Nothing };

	struct FRule
	{
		std::string Check;
		int From = 0, To = 0; // 26.30 is 2630
		EWant Wanted = Maybe;
		int Least = 1;
		std::string Note;
	};

	inline const char* const BuiltIn = R"RULES(
vehicles          | 11.00 - 11.99 | want  | 1 | motorboats
vehicles          | 12.00 - 12.99 | want  | 1 | motorboats, Choppas from 12.20
vehicles          | 13.00 - 14.99 | want  | 1 | motorboats and Choppas, cars from 13.40
vehicles          | 15.00 - 16.99 | want  | 1 | motorboats and cars, no Choppas
vehicles          | 17.00 - 17.99 | want  | 1 | motorboats, cars and saucers
vehicles          | 18.00 - 26.99 | want  | 1 |
vehicles          | 27.00 - 27.99 | want  | 1 | Shopping Cart, All Terrain Kart, Baller, hoverboard
vehicles          | 28.00 - 30.99 | want  | 1 |

vending_machines  | 11.00 - 16.99 | none  | 0 | vaulted in 11.00, back in 17.00
vending_machines  | 17.00 - 26.99 | want  | 1 | gold bars; about 34 places in 19.x, 33 in 22.x, 29 in 25.x, 27 and the mending ones in 26.x
vending_machines  | 27.00 - 27.99 | want  | 1 | materials, 26.66% of the places empty
vending_machines  | 28.00 - 28.99 | want  | 1 | Mending Machines only
vending_machines  | 29.00 - 30.99 | want  | 1 | Weapon-O-Matics

upgrade_benches   | 11.00 - 14.99 | want  | 1 | for materials
upgrade_benches   | 15.00 - 16.99 | none  | 0 | vaulted in 15.00, characters upgraded instead
upgrade_benches   | 17.00 - 26.99 | want  | 1 | for gold bars; 18 in 21.x and 22.x
upgrade_benches   | 27.00 - 27.99 | none  | 0 | Season OG
upgrade_benches   | 28.00 - 30.99 | maybe | 0 | no return recorded, mod benches instead

reboot_vans       | 11.00 - 30.99 | want  | 1 | in every season since Chapter 1 Season 8 (FISH)
reboot_vans       | 14.40 - 14.49 | maybe | 1 | the wiki says they were vaulted in 14.40 only

supply_drops      | 11.00 - 23.99 | want  | 1 | still there in 23.x
supply_drops      | 24.00 - 26.99 | none  | 0 | combat caches instead
supply_drops      | 27.00 - 27.99 | want  | 1 |
supply_drops      | 28.00 - 28.99 | none  | 0 | combat caches instead
supply_drops      | 29.00 - 30.99 | want  | 1 |

combat_caches     | 11.00 - 23.99 | none  | 0 | new in 24.00
combat_caches     | 24.00 - 26.99 | want  | 1 | from the third circle on, first legendary
combat_caches     | 27.00 - 27.99 | none  | 0 | Season OG
combat_caches     | 28.00 - 28.99 | want  | 1 | always rare
combat_caches     | 29.00 - 30.99 | none  | 0 | vaulted in 29.00

llamas            | 11.00 - 11.99 | want  | 1 | up to 5 in a match
llamas            | 12.00 - 12.00 | none  | 0 | vaulted in 12.00, back in 12.10
llamas            | 12.10 - 16.99 | want  | 1 | up to 5 in a match
llamas            | 17.00 - 24.99 | want  | 1 | as a walking animal
llamas            | 25.00 - 25.99 | maybe | 0 | only the Cursed Llama in 25.30
llamas            | 26.00 - 26.99 | want  | 1 | as a walking animal
llamas            | 27.00 - 27.99 | want  | 1 | the standing one
llamas            | 28.00 - 29.99 | maybe | 0 |
llamas            | 30.00 - 30.99 | none  | 0 |

foraged_items     | 11.00 - 17.99 | want  | 1 |
foraged_items     | 18.00 - 18.99 | maybe | 1 | no source found
foraged_items     | 19.00 - 19.99 | want  | 1 | peppers and slurp mushrooms among them
foraged_items     | 20.00 - 20.99 | maybe | 1 | peppers and slurp mushrooms left in 20.00, nothing said about the rest
foraged_items     | 21.00 - 24.99 | want  | 1 | slurp mushrooms until 22.40, slap berries from 23.00
foraged_items     | 25.00 - 30.99 | maybe | 1 | slap berries left in 25.00, so their bushes may rightly be empty

characters        | 11.00 - 11.99 | none  | 0 | henchmen came with 12.00
characters        | 12.00 - 18.99 | want  | 1 |
characters        | 19.00 - 19.99 | want  | 1 | The Foundation, Gunnar from 19.20
characters        | 20.00 - 20.99 | want  | 1 | Slone, Gunnar, Huntmaster Saber, IO Hunters
characters        | 21.00 - 21.99 | want  | 1 | Darth Vader and Stormtroopers in 21.10
characters        | 22.00 - 22.99 | want  | 1 | The Herald, Darth Vader and Stormtroopers in 22.30
characters        | 23.00 - 23.99 | want  | 1 | 18 friendly ones and The Ageless Champion, three vault bosses in 23.40 only
characters        | 24.00 - 24.99 | want  | 1 | about 25 friendly ones over the season, three Highcards
characters        | 25.00 - 26.99 | want  | 1 | 16 friendly ones, bosses and guards
characters        | 27.00 - 27.99 | none  | 0 | Season OG
characters        | 28.00 - 30.99 | want  | 1 | 12 to 23 friendly ones and the bosses

animals           | 11.00 - 12.99 | none  | 0 |
animals           | 13.00 - 15.99 | maybe | 1 | loot sharks only
animals           | 16.00 - 18.99 | want  | 1 |
animals           | 19.00 - 20.99 | want  | 1 | wolves, boars, frogs, chickens, loot sharks, Klombo from 19.10 to 19.40
animals           | 21.00 - 21.99 | want  | 1 | no chickens
animals           | 22.00 - 22.99 | want  | 1 | no chickens, frogs or boars in 22.20, all back in 22.30
animals           | 23.00 - 23.99 | want  | 1 | chickens, wolves, boars, frogs and crows, no loot sharks
animals           | 24.00 - 24.99 | want  | 1 | chickens, no boars, wolves or frogs
animals           | 25.00 - 26.99 | want  | 1 | 26.x: chickens, frogs, raptors, no boars or wolves
animals           | 27.00 - 27.99 | none  | 0 | Season OG
animals           | 28.00 - 29.99 | want  | 1 | chickens and frogs
animals           | 30.00 - 30.99 | none  | 0 |

campfires         | 11.00 - 30.99 | want  | 1 | the ones on the map were always there, only the trap item came and went (FISH)

ziplines          | 11.00 - 11.39 | want  | 1 |
ziplines          | 11.40 - 11.49 | maybe | 1 | switched off for a while
ziplines          | 11.50 - 17.99 | want  | 1 |
ziplines          | 18.00 - 26.99 | want  | 1 | only missing while Epic had them switched off for a bug (FISH)
ziplines          | 27.00 - 27.99 | want  | 1 | no ascenders

gas_pumps         | 11.00 - 13.39 | maybe | 1 | the pumps on the map are only for show before cars came with 13.40
gas_pumps         | 13.40 - 17.99 | want  | 1 |
gas_pumps         | 18.00 - 30.99 | maybe | 1 | no source found; service stations instead in 30.00

bounty_boards     | 11.00 - 15.99 | none  | 0 | new in 16.00
bounty_boards     | 16.00 - 17.99 | want  | 1 |
bounty_boards     | 18.00 - 18.99 | maybe | 1 | no source found
bounty_boards     | 19.00 - 24.39 | want  | 1 | no update list takes them out except in 21.40
bounty_boards     | 21.40 - 21.49 | none  | 0 | versus boards instead
bounty_boards     | 24.40 - 24.49 | none  | 0 | vaulted in 24.40
bounty_boards     | 25.00 - 26.99 | want  | 1 | called job boards
bounty_boards     | 27.00 - 27.99 | none  | 0 | Season OG
bounty_boards     | 28.00 - 30.99 | maybe | 1 |

holo_chests       | 11.00 - 22.09 | none  | 0 | new in 22.10
holo_chests       | 22.10 - 26.99 | want  | 1 | every place filled
holo_chests       | 27.00 - 27.99 | none  | 0 | Season OG
holo_chests       | 28.00 - 30.99 | maybe | 0 | no return recorded

special_chests    | 11.00 - 11.99 | maybe | 1 | none known
special_chests    | 12.00 - 13.99 | want  | 1 | GHOST and SHADOW chests in the bases and vaults: rare or better guns
special_chests    | 14.00 - 14.99 | want  | 1 | Doom chests at Doom's Domain, Stark and S.H.I.E.L.D. chests: rare or better guns, Stark's epic or legendary
special_chests    | 15.00 - 15.99 | maybe | 1 | none known, safes are new
special_chests    | 16.00 - 16.99 | maybe | 1 | bunker chests, with high tier loot
special_chests    | 17.00 - 17.99 | want  | 1 | IO chests at the satellite stations, cosmic chests, five kinds in the Mothership's vault
special_chests    | 18.00 - 18.99 | maybe | 1 | Sideways chests, only in the Sideways
special_chests    | 19.00 - 20.99 | want  | 1 | Seven chests at the Sanctuary and the outposts, IO chests: rare to legendary
special_chests    | 21.00 - 21.99 | maybe | 1 | Seven chests, Imperial chests for Star Wars
special_chests    | 22.00 - 22.99 | maybe | 1 | chrome chests; the key vaults have rare chests, and high security ones two supply drops and a safe
special_chests    | 23.00 - 23.99 | want  | 1 | Oathbound chests; Cold Blooded Coffers in the vaults: epic, legendary and exotic
special_chests    | 24.00 - 26.99 | maybe | 1 | the vaults have rare chests; footlockers (Attack on Titan) and Republic chests came for a while
special_chests    | 27.00 - 27.99 | maybe | 1 | no vaults in Season OG
rare_chests       | 11.00 - 26.99 | want  | 1 | a small chance to take the place of a normal one; only epic and legendary weapons
rare_chests       | 27.00 - 27.99 | none  | 0 | Season OG (FISH)
rare_chests       | 28.00 - 30.99 | want  | 1 |
rare_ammo_boxes   | 11.00 - 26.99 | want  | 1 | about 10% of the ammo boxes
rare_ammo_boxes   | 27.00 - 27.99 | none  | 0 | Season OG (FISH)
rare_ammo_boxes   | 28.00 - 29.99 | want  | 1 | about 10%
rare_ammo_boxes   | 30.00 - 30.99 | want  | 1 | 20%
)RULES";

	inline std::string Trim(const std::string& Text)
	{
		auto First = Text.find_first_not_of(" \t\r\n"), Last = Text.find_last_not_of(" \t\r\n");
		return First == std::string::npos ? std::string() : Text.substr(First, Last - First + 1);
	}

	inline bool Parse(const std::string& Line, FRule& Rule)
	{
		std::vector<std::string> Parts;
		std::stringstream Stream(Line);
		std::string Part;

		while (std::getline(Stream, Part, '|'))
			Parts.push_back(Trim(Part));

		double From = 0, To = 0;

		if (Parts.size() < 3 || Parts[0].empty())
			return false;

		int Read = sscanf_s(Parts[1].c_str(), "%lf - %lf", &From, &To);

		if (Read < 1)
			return false;

		if (Parts[2] == "want")
			Rule.Wanted = Want;
		else if (Parts[2] == "maybe")
			Rule.Wanted = Maybe;
		else if (Parts[2] == "none")
			Rule.Wanted = Nothing;
		else
			return false;

		Rule.Check = Parts[0];
		Rule.From = (int)std::lround(From * 100);
		Rule.To = Read < 2 ? Rule.From : (int)std::lround(To * 100);
		Rule.Least = Parts.size() > 3 ? (std::max)(1, atoi(Parts[3].c_str())) : 1;
		Rule.Note = Parts.size() > 4 ? Parts[4] : "";

		for (auto& Letter : Rule.Note) // it ends up in a JSON file
		{
			if (Letter == '"' || Letter == '\\' || (unsigned char)Letter < 32)
				Letter = ' ';
		}

		return true;
	}

	inline int Add(std::istream& Stream, std::vector<FRule>& Rules, const char* Where)
	{
		std::string Line;
		int Number = 0, Added = 0;

		while (std::getline(Stream, Line))
		{
			++Number;
			Line = Trim(Line);

			if (Line.empty() || Line[0] == '#')
				continue;

			FRule Rule;

			if (Parse(Line, Rule))
			{
				Rules.push_back(Rule);
				++Added;
			}
			else
			{
				LOG_WARN(LogDev, "[Test] line {} of {} isn't a rule: {}", Number, Where, Line);
			}
		}

		return Added;
	}

	inline const std::vector<FRule>& GetRules()
	{
		static const std::vector<FRule> Rules = [] {
			std::vector<FRule> Result;
			std::istringstream Ours(BuiltIn);
			int Known = Add(Ours, Result, "testseasons.h"), Corrected = 0;
			wchar_t Temp[MAX_PATH]{};
			GetTempPathW(MAX_PATH, Temp);
			std::ifstream File(std::wstring(Temp) + L"FishMP\\test-seasons.txt");

			if (File)
				Corrected = Add(File, Result, "test-seasons.txt");

			LOG_INFO(LogDev, "[Test] {} rules for what each version has, and {} from test-seasons.txt.", Known, Corrected);
			return Result;
		}();

		return Rules;
	}

	inline FRule Get(const std::string& Check)
	{
		int Version = (int)std::lround((double)Fortnite_Version * 100);
		FRule Result;

		for (auto& Rule : GetRules())
		{
			if (Rule.Check == Check && Version >= Rule.From && Version <= Rule.To)
				Result = Rule;
		}

		return Result;
	}
}
