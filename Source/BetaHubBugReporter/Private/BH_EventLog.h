// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#pragma once

#include "CoreMinimal.h"

/** Who recorded an event: the plugin, watching the engine, or the game itself. */
enum class EBH_EventSource : uint8
{
    Engine,
    Game
};

/** One thing that happened in the game, as the events module keeps it. */
struct FBH_GameEvent
{
    /** FPlatformTime::Seconds() when it happened. */
    double Time = 0.0;
    FString Name;
    /** In the order given; keys unique. */
    TArray<TPair<FString, FString>> Values;
    /** Where in the world, when the game says so. */
    TOptional<FVector> Location;
    EBH_EventSource Source = EBH_EventSource::Game;
    /** How many times it happened, each within the fold's seconds of the one before (log errors of one category, hitches, a window resized again). */
    int32 Count = 1;
};

/** How much a log keeps. */
struct FBH_EventLimits
{
    int32 MaxEvents = 300;
    double MaxAgeSeconds = 600.0;
    int32 MaxBytes = 64 * 1024;
};

/**
 * The game's recent events, oldest first, kept within limits: past any of them the oldest go.
 * Nothing leaves the machine from here; a report takes a copy.
 */
class FBH_EventLog
{
public:
    explicit FBH_EventLog(const FBH_EventLimits& InLimits);

    /** Which earlier event, within the fold's seconds, a repeat is counted into instead of kept apart. */
    enum class EFold : uint8
    {
        /** The same name and values: an error that repeats. */
        SameValues,
        /** The same name; the latest values win: a window dragged to a new size. */
        SameName
    };

    /** Adds Event at its place in time (a late one goes before newer ones). A repeat within FoldSeconds of its newest match folds into it, with other events in between. */
    void Add(FBH_GameEvent Event, double FoldSeconds = 0.0, EFold Fold = EFold::SameValues);

    /** The events no older than the limit at Now. */
    TArray<FBH_GameEvent> Window(double Now) const;

    int32 Num() const { return Events.Num(); }
    void Reset();

    /** Why Name cannot name an event or a value, or empty: 1 to MaxNameChars letters, digits, '.', '_' or '-'. */
    static FString CheckName(const FString& Name);
    static constexpr int32 MaxNameChars = 48;
    static constexpr int32 MaxValues = 8;
    static constexpr int32 MaxValueChars = 64;

    /** About how many bytes the event takes in the report's file. */
    static int32 Bytes(const FBH_GameEvent& Event);

private:
    void Trim(double Now);

    FBH_EventLimits Limits;
    TArray<FBH_GameEvent> Events;
    int32 TotalBytes = 0;
};

namespace BH_EventsReport
{
    /** The file's format, its version and when its time scale ends: what BetaHub reads it by. */
    inline const TCHAR* Format = TEXT("betahub-events");
    constexpr int32 Version = 1;
    inline const TCHAR* EndsAt = TEXT("form_opened");

    /** The name BetaHub knows the file by: betahub-events-v<Version>.json. */
    FString UploadName();

    /** The report's file: every event with its seconds counted back from EndsAtTime (the form opening). */
    FString Json(const TArray<FBH_GameEvent>& Events, double EndsAtTime);

    /** One line per event, newest last, for the row's preview: "-12.3 s  level.loaded  map=Bridge". */
    FString Preview(const TArray<FBH_GameEvent>& Events, double EndsAtTime);
}
