// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#include "BH_EventLog.h"
#include "Containers/StringConv.h"

namespace
{
    /** What an event costs in the file beyond its name and values: seconds, source, count, braces and quotes. */
    constexpr int32 EventOverheadBytes = 80;
    constexpr int32 LocationBytes = 48;
    /** A value's key quotes, colon and comma; the value's own quotes come with its text. */
    constexpr int32 ValueOverheadBytes = 4;
    /** Seconds and coordinates in the file: to the hundredth. */
    constexpr double FileRounding = 100.0;

    double Rounded(double Value)
    {
        return FMath::RoundToDouble(Value * FileRounding) / FileRounding;
    }

    /** UE's JSON writer prints doubles with 17 digits (-3.1 as -3.1000000000000001): the file is written by hand. */
    FString JsonNumber(double Value)
    {
        return FString::SanitizeFloat(Rounded(Value));
    }

    FString JsonString(const FString& Text)
    {
        FString Out(TEXT("\""));
        for (const TCHAR C : Text)
        {
            switch (C)
            {
                case TEXT('"'): Out += TEXT("\\\""); break;
                case TEXT('\\'): Out += TEXT("\\\\"); break;
                case TEXT('\n'): Out += TEXT("\\n"); break;
                case TEXT('\r'): Out += TEXT("\\r"); break;
                case TEXT('\t'): Out += TEXT("\\t"); break;
                default:
                    if (C < 0x20)
                    {
                        Out += FString::Printf(TEXT("\\u%04x"), static_cast<int32>(C));
                    }
                    else
                    {
                        Out.AppendChar(C);
                    }
            }
        }
        Out.AppendChar(TEXT('"'));
        return Out;
    }

    bool IsNameChar(TCHAR C)
    {
        return (C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('A') && C <= TEXT('Z')) || (C >= TEXT('0') && C <= TEXT('9'))
            || C == TEXT('.') || C == TEXT('_') || C == TEXT('-');
    }
}

FBH_EventLog::FBH_EventLog(const FBH_EventLimits& InLimits)
    : Limits(InLimits)
{
}

void FBH_EventLog::Add(FBH_GameEvent Event, double FoldSeconds, EFold Fold)
{
    if (FoldSeconds > 0.0)
    {
        // Its match within the seconds, with other events in between: errors of two categories alternating still fold.
        for (int32 i = Events.Num() - 1; i >= 0 && Events[i].Time >= Event.Time - FoldSeconds; --i)
        {
            const FBH_GameEvent& Kept = Events[i];
            if (Kept.Time <= Event.Time + FoldSeconds && Kept.Name == Event.Name && (Fold == EFold::SameName || Kept.Values == Event.Values))
            {
                FBH_GameEvent Folded = Events[i];
                TotalBytes -= Bytes(Folded);
                Events.RemoveAt(i);
                Folded.Count += Event.Count;
                Folded.Time = FMath::Max(Folded.Time, Event.Time);
                // Equal for SameValues; the newest for SameName.
                Folded.Values = MoveTemp(Event.Values);
                Event = MoveTemp(Folded);
                break;
            }
        }
    }
    TotalBytes += Bytes(Event);
    // A late one (a log error taken in a frame after it was written) goes to its place in time.
    int32 At = Events.Num();
    while (At > 0 && Events[At - 1].Time > Event.Time)
    {
        --At;
    }
    Events.Insert(MoveTemp(Event), At);
    Trim(Events.Last().Time);
}

void FBH_EventLog::Trim(double Now)
{
    int32 Drop = 0;
    while (Drop < Events.Num()
           && (Events.Num() - Drop > Limits.MaxEvents || TotalBytes > Limits.MaxBytes || Events[Drop].Time < Now - Limits.MaxAgeSeconds))
    {
        TotalBytes -= Bytes(Events[Drop]);
        ++Drop;
    }
    if (Drop > 0)
    {
        Events.RemoveAt(0, Drop);
    }
}

TArray<FBH_GameEvent> FBH_EventLog::Window(double Now) const
{
    return Events.FilterByPredicate([this, Now](const FBH_GameEvent& E) { return E.Time >= Now - Limits.MaxAgeSeconds && E.Time <= Now; });
}

void FBH_EventLog::Reset()
{
    Events.Reset();
    TotalBytes = 0;
}

FString FBH_EventLog::CheckName(const FString& Name)
{
    if (Name.IsEmpty() || Name.Len() > MaxNameChars)
    {
        return FString::Printf(TEXT("it takes 1 to %d characters"), MaxNameChars);
    }
    for (const TCHAR C : Name)
    {
        if (!IsNameChar(C))
        {
            return TEXT("it takes only the letters a-z and A-Z, digits, '.', '_' and '-'");
        }
    }
    return FString();
}

int32 FBH_EventLog::Bytes(const FBH_GameEvent& Event)
{
    // As the file holds it: UTF-8, escaped (a control character takes six bytes). Names and keys are plain ASCII.
    int32 Total = EventOverheadBytes + Event.Name.Len();
    for (const TPair<FString, FString>& Value : Event.Values)
    {
        Total += Value.Key.Len() + FTCHARToUTF8(*JsonString(Value.Value)).Length() + ValueOverheadBytes;
    }
    return Total + (Event.Location.IsSet() ? LocationBytes : 0);
}

FString BH_EventsReport::UploadName()
{
    return FString::Printf(TEXT("%s-v%d.json"), Format, Version);
}

FString BH_EventsReport::Json(const TArray<FBH_GameEvent>& Events, double EndsAtTime)
{
    TArray<FString> Items;
    for (const FBH_GameEvent& E : Events)
    {
        FString Item = FString::Printf(TEXT("{\"seconds\":%s,\"name\":%s,\"source\":\"%s\",\"values\":{%s}"),
            *JsonNumber(E.Time - EndsAtTime), *JsonString(E.Name), E.Source == EBH_EventSource::Engine ? TEXT("engine") : TEXT("game"),
            *FString::JoinBy(E.Values, TEXT(","), [](const TPair<FString, FString>& Value) { return JsonString(Value.Key) + TEXT(":") + JsonString(Value.Value); }));
        if (E.Location.IsSet())
        {
            const FVector& Where = E.Location.GetValue();
            Item += FString::Printf(TEXT(",\"location\":[%s,%s,%s]"), *JsonNumber(Where.X), *JsonNumber(Where.Y), *JsonNumber(Where.Z));
        }
        if (E.Count > 1)
        {
            Item += FString::Printf(TEXT(",\"count\":%d"), E.Count);
        }
        Items.Add(Item + TEXT("}"));
    }
    return FString::Printf(TEXT("{\"format\":\"%s\",\"version\":%d,\"ends_at\":\"%s\",\"events\":[%s]}"),
        Format, Version, EndsAt, *FString::Join(Items, TEXT(",")));
}

FString BH_EventsReport::Preview(const TArray<FBH_GameEvent>& Events, double EndsAtTime)
{
    TArray<FString> Lines;
    for (const FBH_GameEvent& E : Events)
    {
        FString Line = FString::Printf(TEXT("%.1f s  %s"), E.Time - EndsAtTime, *E.Name);
        if (E.Values.Num() > 0)
        {
            Line += TEXT("  ") + FString::JoinBy(E.Values, TEXT(" "),
                [](const TPair<FString, FString>& Value) { return Value.Key + TEXT("=") + Value.Value; });
        }
        if (E.Count > 1)
        {
            Line += FString::Printf(TEXT(" (%d×)"), E.Count);
        }
        Lines.Add(Line);
    }
    return FString::Join(Lines, TEXT("\n"));
}
