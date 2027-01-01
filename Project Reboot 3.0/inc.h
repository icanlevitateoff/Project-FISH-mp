#define ABOVE_S20
#pragma once

#include <Windows.h>
#include <iostream>
#include <format>
#include <string>

typedef unsigned short uint16;
typedef unsigned char uint8;
typedef char int8;
typedef short int16;
typedef int int32;
typedef __int64 int64;
typedef unsigned int uint32;
typedef char ANSICHAR;
typedef uint32_t CodeSkipSizeType;
typedef unsigned __int64 uint64;

extern inline int Engine_Version = 0; // For example, 420, 421, etc. // Prevent using this when possible.
extern inline double Fortnite_Version = 0; // For example, 4.1, 6.21, etc. // Prevent using this when possible.
extern inline int Fortnite_CL = 0; // the build's number at Epic. Only known on the first builds and on the ones without a GetEngineVersion that we can find.

// Epic released 30.00 (Chapter 5 Season 3) twice. Everything that is listed by address is for CL 33962396: in the other one, CL 33760522,
// the same addresses are other functions.
static inline bool Is3000() { return Fortnite_Version > 29.999 && Fortnite_Version < 30.001; }
static inline bool Is2800() { return Fortnite_Version > 27.999 && Fortnite_Version < 28.001; } // Chapter 5 Season 1, CL 29915848
static inline bool IsUnknown3000() { return Is3000() && Fortnite_CL != 33962396; }

// Builds whose map streams in and whose exe is a player's build that we run as a server: they all need the same help with roles,
// replication, pickups and doors. Written for 26.30; 24.40 showed the same bugs in its first match.
// 21.10 and 22.30 are the builds right before and after the ones with Byfron, which can't run here.
static inline bool HasServerFixes() { return Fortnite_Version > 22.299 || Fortnite_Version > 21.099 && Fortnite_Version < 21.101; }

// 25.30 and 26.30, which are close enough for most of what is made for 26.30 (menus, ziplines, hot spots).
static inline bool HasLateFixes()
{
	return Fortnite_Version > 26.299 && Fortnite_Version < 26.301 || Fortnite_Version > 25.299 && Fortnite_Version < 25.301;
}

// Builds whose ziplines and ascenders get help (zipline26.h and the files around it).
static inline bool HasRides() { return HasLateFixes() || Fortnite_Version > 22.299 && Fortnite_Version < 24.401; }

// Builds whose loot works like 26.30's: some weapon tables are made while the game runs.
static inline bool HasNewLoot() { return HasServerFixes(); }

// Up to 12.00, properties are objects like any other. 12.00 has them like that too, though its engine calls itself 4.25.
static inline bool ArePropertiesObjects() { return Fortnite_Version < 12.10; }

// Early Chapter 2 builds that fill the match with the game's own bots (gamebots11.h) and share 11.50's fixes for loot and replication.
static inline bool UsesGameBots()
{
	return Fortnite_Version > 11.499 && Fortnite_Version < 11.501 || Fortnite_Version > 11.999 && Fortnite_Version < 12.001 || Fortnite_Version > 12.609 && Fortnite_Version < 12.611
		|| Fortnite_Version > 13.399 && Fortnite_Version < 13.401;
}

// The rest of Chapter 2 and early Chapter 3: pickups come up asleep and with a client's role there too, so players never see them
// (11.50, 12.x, and most likely 13.40: 3464 pieces of floor loot spawned and none was seen, 28 December).
static inline bool HasOldLootFixes() { return Fortnite_Version >= 11 && Fortnite_Version < 20; }

// 28.00 and 30.00: vaults and bunkers with rare chests and weapon cases (BuildingContainer.cpp).
static inline bool HasWeaponCases() { return Fortnite_Version > 27.999 && Fortnite_Version < 28.001 || Fortnite_Version > 29.999 && Fortnite_Version < 30.001; }

// Chests and ammo boxes get a loot tier, which decides their look and what is in them (tiers26.h).
static inline bool HasContainerTiers() { return Fortnite_Version > 26.299 && Fortnite_Version < 26.301 || HasWeaponCases() || UsesGameBots(); }

// Unreal 5.0 has positions as doubles like the later ones, but its world time is still a float.
static inline bool HasDoubleTime() { return Engine_Version >= 500 && Fortnite_Version >= 22; }

// The battle royale map from Chapter 4 on. Season OG has none of the Chapter 4 maps: its own one is in a plugin of the game, and
// opening a map that isn't there ends in the lobby map and a crash.
// Chapter 5's is Helios (seen in 30.00's files).
static inline const wchar_t* GetChapter4Map() { return Fortnite_Version >= 28 ? L"Helios_Terrain" : Fortnite_Version >= 27 ? L"/Rufus/Game/Athena/Maps/Athena_Terrain" : L"Asteria_Terrain"; }
static inline const wchar_t* GetOpenChapter4Map() { return Fortnite_Version >= 28 ? L"open Helios_Terrain" : Fortnite_Version >= 27 ? L"open /Rufus/Game/Athena/Maps/Athena_Terrain" : L"open Asteria_Terrain"; }

// #define PROD // this doesnt do anything besides remove processeventhook and some assert stuff
// DEPRECATED ^^^ (see Globals::bDeveloperMode)

// #define ABOVE_S20

struct PlaceholderBitfield
{
	uint8_t First : 1;
	uint8_t Second : 1;
	uint8_t Third : 1;
	uint8_t Fourth : 1;
	uint8_t Fifth : 1;
	uint8_t Sixth : 1;
	uint8_t Seventh : 1;
	uint8_t Eighth : 1;
};

#define MS_ALIGN(n) __declspec(align(n))
#define FORCENOINLINE __declspec(noinline)	

#define ENUM_CLASS_FLAGS(Enum) \
	inline           Enum& operator|=(Enum& Lhs, Enum Rhs) { return Lhs = (Enum)((__underlying_type(Enum))Lhs | (__underlying_type(Enum))Rhs); } \
	inline           Enum& operator&=(Enum& Lhs, Enum Rhs) { return Lhs = (Enum)((__underlying_type(Enum))Lhs & (__underlying_type(Enum))Rhs); } \
	inline           Enum& operator^=(Enum& Lhs, Enum Rhs) { return Lhs = (Enum)((__underlying_type(Enum))Lhs ^ (__underlying_type(Enum))Rhs); } \
	inline constexpr Enum  operator| (Enum  Lhs, Enum Rhs) { return (Enum)((__underlying_type(Enum))Lhs | (__underlying_type(Enum))Rhs); } \
	inline constexpr Enum  operator& (Enum  Lhs, Enum Rhs) { return (Enum)((__underlying_type(Enum))Lhs & (__underlying_type(Enum))Rhs); } \
	inline constexpr Enum  operator^ (Enum  Lhs, Enum Rhs) { return (Enum)((__underlying_type(Enum))Lhs ^ (__underlying_type(Enum))Rhs); } \
	inline constexpr bool  operator! (Enum  E)             { return !(__underlying_type(Enum))E; } \
	inline constexpr Enum  operator~ (Enum  E)             { return (Enum)~(__underlying_type(Enum))E; }

#define UNLIKELY(x)			(x)

inline bool AreVehicleWeaponsEnabled()
{
	return Fortnite_Version > 6;
}

inline bool IsRestartingSupported()
{
	return Engine_Version >= 419 && Engine_Version < 424;
}

/*

enum class AllocatorType
{
	VIRTUALALLOC,
	FMEMORY
};

class InstancedAllocator
{
public:
	AllocatorType allocatorType;

	static void* Allocate(AllocatorType type, size_t Size);

	void* Allocate(size_t Size)
	{
		return Allocate(allocatorType, Size);
	}
};

*/

struct PadHex10 { char Pad[0x10]; };
struct PadHex18 { char Pad[0x18]; };
struct PadHexA8 { char Pad[0xA8]; };
struct PadHexB0 { char Pad[0xB0]; };