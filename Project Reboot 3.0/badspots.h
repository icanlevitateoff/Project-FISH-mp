#pragma once

// Places where bots get stuck, learned over several matches (FISH's idea, 28 December). Each time a bot gives up at a place, it's counted in
// %TEMP%/FishMP/badspots-<version>.txt, one line per place: "x y z times matches". Once that happened in two matches, bots that just walk
// around pick another way. A single match doesn't count, because it may have been something a player built.
//
// Report, IsBad and Crosses can be used by any bot code, on the game's own thread. Deleting the file forgets everything.

#include "reboot.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace BadSpots
{
	struct FSpot { int Times = 0, Matches = 0; bool bThisMatch = false; };

	constexpr double Width = 200, Height = 300; // of one place
	constexpr int MatchesNeeded = 2;

	inline std::map<std::array<int, 3>, FSpot> Spots;
	inline bool bLoaded = false, bChanged = false;
	inline UObject* Match = nullptr;
	inline ULONGLONG NextSave = 0;

	inline std::array<int, 3> CellOf(const FVector& Place)
	{
		return { (int)std::floor(Place.X / Width), (int)std::floor(Place.Y / Width), (int)std::floor(Place.Z / Height) };
	}

	inline std::filesystem::path GetFile()
	{
		wchar_t Temp[MAX_PATH]{};
		GetTempPathW(MAX_PATH, Temp);
		return std::filesystem::path(Temp) / "FishMP" / std::format("badspots-{:.2f}.txt", Fortnite_Version);
	}

	inline int CountAvoided()
	{
		int Count = 0;

		for (auto& [Cell, Spot] : Spots)
			Count += Spot.Matches >= MatchesNeeded;

		return Count;
	}

	// Reads the file once, and notices when a new match has begun.
	inline void Prepare()
	{
		if (auto World = (UObject*)GetWorld(); World != Match)
		{
			Match = World;

			for (auto& [Cell, Spot] : Spots)
				Spot.bThisMatch = false;
		}

		if (bLoaded)
			return;

		bLoaded = true;
		std::ifstream File(GetFile());
		std::string Line;

		while (std::getline(File, Line))
		{
			std::istringstream Words(Line);
			double X, Y, Z;
			FSpot Spot;

			if (Words >> X >> Y >> Z >> Spot.Times >> Spot.Matches)
				Spots[{ (int)std::floor(X / Width), (int)std::floor(Y / Width), (int)std::floor(Z / Height) }] = Spot;
		}

		LOG_INFO(LogAI, "BadSpots: {} places known where bots got stuck, {} of them avoided.", Spots.size(), CountAvoided());
	}

	inline void Save()
	{
		if (!bChanged || GetTickCount64() < NextSave)
			return;

		bChanged = false;
		NextSave = GetTickCount64() + 30000;
		std::error_code Error;
		std::filesystem::create_directories(GetFile().parent_path(), Error);
		std::ofstream File(GetFile(), std::ios::trunc);

		for (auto& [Cell, Spot] : Spots)
			File << std::format("{:.0f} {:.0f} {:.0f} {} {}\n", (Cell[0] + 0.5) * Width, (Cell[1] + 0.5) * Width, (Cell[2] + 0.5) * Height, Spot.Times, Spot.Matches);
	}

	inline void Report(const FVector& Place)
	{
		Prepare();
		auto Cell = CellOf(Place);

		if (Spots.size() >= 20000 && !Spots.contains(Cell))
			return;

		auto& Spot = Spots[Cell];
		++Spot.Times;
		Spot.Matches += !Spot.bThisMatch;
		Spot.bThisMatch = true;
		bChanged = true;
		Save();
	}

	inline bool IsBad(const FVector& Place)
	{
		Prepare();
		auto Found = Spots.find(CellOf(Place));
		return Found != Spots.end() && Found->second.Matches >= MatchesNeeded;
	}

	// Whether a way leads through such a place. Its first 3 metres don't count: the bot may be standing in one.
	inline bool Crosses(const std::vector<FVector>& Points)
	{
		double Walked = 0;

		for (size_t i = 1; i < Points.size(); ++i)
		{
			auto& From = Points[i - 1];
			auto& To = Points[i];
			double X = To.X - From.X, Y = To.Y - From.Y, Z = To.Z - From.Z, Length = std::sqrt(X * X + Y * Y + Z * Z);

			for (double Done = 0; Done < Length; Done += 100)
			{
				if (Walked + Done > 300 && IsBad(FVector(From.X + X * Done / Length, From.Y + Y * Done / Length, From.Z + Z * Done / Length)))
					return true;
			}

			Walked += Length;
		}

		return false;
	}
}
