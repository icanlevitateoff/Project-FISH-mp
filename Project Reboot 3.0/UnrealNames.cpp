#include "NameTypes.h"

#include "reboot.h"
#include "UnrealString.h"

#include "KismetStringLibrary.h"
#include <format>

// SEH-guarded: the game crashes on a name that isn't one, such as one read from an object that is gone.
// Nothing with a destructor may live in this frame.
static bool TryNameToString(UObject* Library, UFunction* Function, void* Params)
{
	__try
	{
		Library->ProcessEvent(Function, Params);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}
}

// Who asked, as places in our DLL (and the game) for the log.
static void LogBadName(uint64 Raw)
{
	static int Logged = 0;

	if (++Logged > 20)
		return;

	void* Frames[16]{};
	int Count = CaptureStackBackTrace(1, 16, Frames, nullptr);
	auto Exe = GetModuleHandleW(0);
	std::string Text;

	for (int i = 0; i < Count; ++i)
	{
		HMODULE Module = nullptr;

		if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)Frames[i], &Module))
			Text += std::format(" {}+0x{:x}", Module == Exe ? "exe" : "dll", __int64(Frames[i]) - __int64(Module));
	}

	LOG_ERROR(LogDev, "Name 0x{:x} isn't a name; read as BadName. Asked by:{}", Raw, Text);
}

std::string FName::ToString() const
{
	static auto KismetStringLibrary = FindObject<UKismetStringLibrary>(L"/Script/Engine.Default__KismetStringLibrary");

	static auto Conv_NameToString = FindObject<UFunction>(L"/Script/Engine.KismetStringLibrary.Conv_NameToString");

	struct { FName InName; FString OutStr; } Conv_NameToString_Params{ *this };

	if (!TryNameToString(KismetStringLibrary, Conv_NameToString, &Conv_NameToString_Params))
	{
		uint64 Raw = 0;
		memcpy(&Raw, this, sizeof(FName) < sizeof(Raw) ? sizeof(FName) : sizeof(Raw));
		LogBadName(Raw);
		return "BadName";
	}

	auto Str = Conv_NameToString_Params.OutStr.ToString();
	
	Conv_NameToString_Params.OutStr.Data.FreeEngine(); // The engine made this string for us.

	return Str;
}

#if 0
int32 FName::Compare(const FName& Other) const
{
	if (GetComparisonIndexFast() == Other.GetComparisonIndexFast())
	{
		return GetNumber() - Other.GetNumber();
	}
	// Names don't match. This means we don't even need to check numbers.
	else
	{
		// return ToString() == Other.ToString(); // FOR REAL!! (Milxnor)
		/* TNameEntryArray& Names = GetNames();
		const FNameEntry* const ThisEntry = GetComparisonNameEntry();
		const FNameEntry* const OtherEntry = Other.GetComparisonNameEntry();

		FNameBuffer TempBuffer1;
		FNameBuffer TempBuffer2;

		// If one or both entries return an invalid name entry, the comparison fails - fallback to comparing the index
		if (ThisEntry == nullptr || OtherEntry == nullptr)
		{
			return GetComparisonIndexFast() - Other.GetComparisonIndexFast();
		}
		// Ansi/Wide mismatch, convert to wide
		else if (ThisEntry->IsWide() != OtherEntry->IsWide())
		{
			return FCStringWide::Stricmp(
				ThisEntry->IsWide() ? ThisEntry->GetWideNamePtr(TempBuffer1.WideName) : StringCast<WIDECHAR>(ThisEntry->GetAnsiNamePtr(TempBuffer1.AnsiName)).Get(),
				OtherEntry->IsWide() ? OtherEntry->GetWideNamePtr(TempBuffer2.WideName) : StringCast<WIDECHAR>(OtherEntry->GetAnsiNamePtr(TempBuffer2.AnsiName)).Get());
		}
		// Both are wide.
		else if (ThisEntry->IsWide())
		{
			return FCStringWide::Stricmp(ThisEntry->GetWideNamePtr(TempBuffer1.WideName), OtherEntry->GetWideNamePtr(TempBuffer2.WideName));
		}
		// Both are ansi.
		else
		{
			return FCStringAnsi::Stricmp(ThisEntry->GetAnsiNamePtr(TempBuffer1.AnsiName), OtherEntry->GetAnsiNamePtr(TempBuffer2.AnsiName));
		} */
	}

	return GetComparisonIndexFast() < Other.GetComparisonIndexFast();
}
#endif

std::string FName::ToString()
{
	return ((const FName*)this)->ToString();
}
