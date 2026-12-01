// Copyright (c) 2024-2026 Upsoft sp. z o. o.
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BH_ReportScreenTestUtil.h"
#include "Components/Border.h"
#include "Components/CheckBox.h"
#include "BH_GameRecorder.h"
#include "BH_IssueClient.h"
#include "BH_NetworkModule.h"

/**
 * The generated BH_ReportScreen asset driven the way a player drives it: key and pad
 * events through Slate, then what the widgets show. Nothing is sent.
 */
#define BH_SCREEN_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext \
    | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

using BH_ScreenTest::FScreen;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenComposeTest, "BetaHub.ReportScreen.Widget.Compose", BH_SCREEN_TEST_FLAGS)
bool FBHScreenComposeTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    if (!Screen.Open(*this))
    {
        return false;
    }

    TestEqual(TEXT("title"), Screen.Text(TEXT("Title")), FString(TEXT("REPORT A BUG")));
    TestEqual(TEXT("screenshot and log, no recorder"), Screen.Find<UVerticalBox>(TEXT("Rows"))->GetChildrenCount(), 2);
    TestEqual(TEXT("row name"), Screen.RowText(0, TEXT("Name")), FString(TEXT("Screenshot")));
    TestTrue(TEXT("row ticked"), Screen.RowChecked(0));
    TestEqual(TEXT("no value while included"), Screen.RowText(0, TEXT("Value")), FString());
    TestEqual(TEXT("log row"), Screen.RowText(1, TEXT("Name")), FString(TEXT("Game log")));
    TestEqual(TEXT("group count"), Screen.Text(TEXT("GroupCount")), FString(TEXT("2 OF 2")));
    TestEqual(TEXT("prompts, description focused"), Screen.Prompts(false),
              TArray<FString>{TEXT("Close"), TEXT("Move"), TEXT("Write"), TEXT("Attachments")});
    TestTrue(TEXT("tabs in the title's place"), Screen.Shown(TEXT("TabsSlot")) && !Screen.Shown(TEXT("Title")));
    TestEqual(TEXT("report tab"), Screen.TabText(false, TEXT("ReportText")), FString(TEXT("REPORT A BUG")));
    TestEqual(TEXT("attachments tab counts what goes along"), Screen.TabText(false, TEXT("AttachmentsCount")), FString(TEXT("2")));
    TestEqual(TEXT("send prompt"), Screen.Prompts(true), TArray<FString>{TEXT("Send report")});
    TestTrue(TEXT("send disabled without text"), FMath::IsWithin(Screen.PromptOpacity(true, 0), 0.0f, 1.0f));
    TestEqual(TEXT("a bug counts towards BetaHub's minimum"), Screen.Text(TEXT("DescriptionTag")), FString(TEXT("0 / 50 min")));
    TestEqual(TEXT("bug label"), Screen.Text(TEXT("DescriptionLabel")), FString(TEXT("WHAT HAPPENED")));
    TestEqual(TEXT("bug prompt"), Screen.Text(TEXT("DescriptionHint")), FString(TEXT("Describe what happened")));
    // The project's own minimum, once BetaHub tells it, replaces the settings'.
    Screen.Widget->SetDescriptionMinimums(40, 80);
    TestEqual(TEXT("the project's minimum"), Screen.Text(TEXT("DescriptionTag")), FString(TEXT("0 / 40 min")));
    TestFalse(TEXT("terms row hidden"), Screen.Shown(TEXT("TermsRow")));
    TestEqual(TEXT("focused label is bold, from the stylesheet's runtime class"),
              Screen.Find<UTextBlock>(TEXT("DescriptionLabel"))->GetFont().TypefaceFontName, FName(TEXT("Bold")));

    Screen.Press(EKeys::Down);
    TestEqual(TEXT("steps label lights up"), Screen.Find<UTextBlock>(TEXT("StepsLabel"))->GetFont().TypefaceFontName, FName(TEXT("Bold")));
    TestEqual(TEXT("description label dims"), Screen.Find<UTextBlock>(TEXT("DescriptionLabel"))->GetFont().TypefaceFontName, FName(TEXT("SemiBold")));

    Screen.Press(EKeys::Down);
    TestEqual(TEXT("attachment prompts"), Screen.Prompts(false),
              TArray<FString>{TEXT("Close"), TEXT("Move"), TEXT("Leave out"), TEXT("Attachments")});
    TestEqual(TEXT("caption follows focus"), Screen.Text(TEXT("CaptionLeft")), FString(TEXT("SCREENSHOT \u00B7 THIS FRAME")));
    TestEqual(TEXT("caption action"), Screen.Text(TEXT("CaptionRightText")), FString(TEXT("Attachments")));

    Screen.Press(EKeys::Enter);
    TestEqual(TEXT("left out"), Screen.RowText(0, TEXT("Value")), FString(TEXT("LEFT OUT")));
    TestFalse(TEXT("box unticked"), Screen.RowChecked(0));
    TestEqual(TEXT("count follows"), Screen.Text(TEXT("GroupCount")), FString(TEXT("1 OF 2")));
    TestEqual(TEXT("and the tab's count"), Screen.TabText(false, TEXT("AttachmentsCount")), FString(TEXT("1")));
    TestEqual(TEXT("include again"), Screen.Prompts(false)[2], FString(TEXT("Include")));
    Screen.Press(EKeys::SpaceBar);
    TestTrue(TEXT("included again"), Screen.RowChecked(0));

    // Full-screen preview.
    Screen.Press(EKeys::P);
    TestTrue(TEXT("preview open"), Screen.Shown(TEXT("Preview")));
    TestFalse(TEXT("form hidden"), Screen.Shown(TEXT("Screen")));
    TestTrue(TEXT("the preview names the item"), Screen.Text(TEXT("PreviewSubtitle")).StartsWith(TEXT("Screenshot \u00B7 ")));
    TestEqual(TEXT("preview count"), Screen.Text(TEXT("PreviewCount")), FString(TEXT("1 OF 2")));
    Screen.Press(EKeys::Down);
    TestEqual(TEXT("next item"), Screen.Text(TEXT("PreviewSubtitle")), FString(TEXT("Game log \u00B7 Last lines \u00B7 the full file is sent")));
    TestEqual(TEXT("log prompts"), Screen.Prompts(false),
              TArray<FString>{TEXT("Back to report"), TEXT("Item"), TEXT("Older lines"), TEXT("Newer lines"), TEXT("Leave out")});
    TestEqual(TEXT("log tail lines"), Screen.Find<UVerticalBox>(TEXT("PreviewLogLines"))->GetChildrenCount(), 3);
    Screen.Press(EKeys::Escape);
    TestFalse(TEXT("preview closed"), Screen.Shown(TEXT("Preview")));
    TestEqual(TEXT("focus returns to the previewed row"), Screen.Text(TEXT("CaptionLeft")), FString(TEXT("GAME LOG \u00B7 ")) + Screen.RowText(1, TEXT("Meta")).ToUpper());

    // The key that opens the preview closes it too.
    Screen.Press(EKeys::P);
    TestTrue(TEXT("P opens the preview"), Screen.Shown(TEXT("Preview")));
    Screen.Press(EKeys::P);
    TestFalse(TEXT("P closes the preview"), Screen.Shown(TEXT("Preview")));
    TestEqual(TEXT("P leaves focus on the previewed row"), Screen.Text(TEXT("CaptionLeft")), FString(TEXT("GAME LOG \u00B7 ")) + Screen.RowText(1, TEXT("Meta")).ToUpper());

    // Up through the grid and the fields to the type row; make it a suggestion.
    for (int32 i = 0; i < 4; ++i)
    {
        Screen.Press(EKeys::Up);
    }
    TestEqual(TEXT("type prompt"), Screen.Prompts(false)[2], FString(TEXT("Bug or suggestion")));
    Screen.Press(EKeys::Right);
    TestEqual(TEXT("suggestion title"), Screen.Text(TEXT("Title")), FString(TEXT("SUGGEST AN IDEA")));
    TestEqual(TEXT("report tab follows the type"), Screen.TabText(false, TEXT("ReportText")), FString(TEXT("SUGGEST AN IDEA")));
    TestFalse(TEXT("no steps for a suggestion"), Screen.Shown(TEXT("StepsField")));
    TestEqual(TEXT("suggestion label"), Screen.Text(TEXT("DescriptionLabel")), FString(TEXT("YOUR IDEA")));
    TestEqual(TEXT("suggestion prompt"), Screen.Text(TEXT("DescriptionHint")), FString(TEXT("Describe your idea")));
    TestEqual(TEXT("suggestion send prompt"), Screen.Prompts(true), TArray<FString>{TEXT("Send suggestion")});
    TestEqual(TEXT("only the screenshot goes with a suggestion"), Screen.Find<UVerticalBox>(TEXT("Rows"))->GetChildrenCount(), 1);

    // Too short for BetaHub: Ctrl+Enter does not send.
    Screen.Find<UMultiLineEditableText>(TEXT("DescriptionInput"))->SetText(FText::FromString(TEXT("Short idea")));
    Screen.Press(EKeys::Enter, true);
    TestEqual(TEXT("still composing"), Screen.Text(TEXT("Title")), FString(TEXT("SUGGEST AN IDEA")));
    TestEqual(TEXT("minimum tag"), Screen.Text(TEXT("DescriptionTag")), FString(TEXT("10 / 80 min")));
    TestTrue(TEXT("send disabled"), FMath::IsWithin(Screen.PromptOpacity(true, 0), 0.0f, 1.0f));

    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenTypeConfirmTest, "BetaHub.ReportScreen.Widget.ConfirmOnTypeMovesOn", BH_SCREEN_TEST_FLAGS)
bool FBHScreenTypeConfirmTest::RunTest(const FString& Parameters)
{
    // Left and right choose the type; Enter, or A on a pad, takes it and goes on to the description.
    for (const bool bPad : {false, true})
    {
        FScreen Screen;
        if (!Screen.Open(*this))
        {
            return false;
        }
        Screen.Press(bPad ? EKeys::Gamepad_DPad_Up : EKeys::Up);
        Screen.Press(bPad ? EKeys::Gamepad_DPad_Right : EKeys::Right);
        Screen.Press(bPad ? EKeys::Gamepad_FaceButton_Bottom : EKeys::Enter);
        const TCHAR* Device = bPad ? TEXT("pad") : TEXT("keyboard");
        TestEqual(FString::Printf(TEXT("%s: still a suggestion"), Device), Screen.Text(TEXT("DescriptionLabel")), FString(TEXT("YOUR IDEA")));
        TestEqual(FString::Printf(TEXT("%s: the description has the focus"), Device),
                  Screen.Find<UTextBlock>(TEXT("DescriptionLabel"))->GetFont().TypefaceFontName, FName(TEXT("Bold")));
        Screen.Close();
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenShortOfMinimumTest, "BetaHub.ReportScreen.Widget.ShortOfMinimumSaysWhy", BH_SCREEN_TEST_FLAGS)
bool FBHScreenShortOfMinimumTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    if (!Screen.Open(*this))
    {
        return false;
    }
    Screen.Press(EKeys::Up);
    Screen.Press(EKeys::Right);
    Screen.TypeInto(TEXT("DescriptionInput"), TEXT("The map should show where my friends are."));
    TestFalse(TEXT("no note before trying to send"), Screen.Shown(TEXT("DescriptionNote")));
    const FBH_ThemeColors Theme = BH_ThemeRecipe::BuiltIn(EBH_BuiltInTheme::Dark);
    auto TagColor = [&Screen]() { return Screen.Find<UTextBlock>(TEXT("DescriptionTag"))->GetColorAndOpacity().GetSpecifiedColor().ToFColorSRGB(); };
    TestEqual(TEXT("the count warns"), TagColor(), Theme.Warn);

    Screen.Press(EKeys::Enter, true);
    TestEqual(TEXT("not sent"), Screen.Text(TEXT("Title")), FString(TEXT("SUGGEST AN IDEA")));
    TestTrue(TEXT("Ctrl+Enter says why"), Screen.Shown(TEXT("DescriptionNote")));
    TestEqual(TEXT("how much is missing"), Screen.Text(TEXT("DescriptionNote")), FString(TEXT("Write at least 80 characters (39 more).")));
    Screen.TypeInto(TEXT("DescriptionInput"), TEXT(", and the route to them as well."));
    TestEqual(TEXT("the note counts down as the player types"), Screen.Text(TEXT("DescriptionNote")), FString(TEXT("Write at least 80 characters (7 more).")));
    Screen.TypeInto(TEXT("DescriptionInput"), TEXT(" From any place."));
    TestFalse(TEXT("enough: the note goes"), Screen.Shown(TEXT("DescriptionNote")));
    TestNotEqual(TEXT("and the count no longer warns"), TagColor(), Theme.Warn);
    Screen.Close();

    // A click on the greyed-out send says why too.
    FScreen Mouse;
    if (!Mouse.Open(*this))
    {
        return false;
    }
    Mouse.Find<UMultiLineEditableText>(TEXT("DescriptionInput"))->SetText(FText::FromString(TEXT("Too short")));
    Mouse.ClickPrompt(true, 0);
    TestEqual(TEXT("a click on the disabled send"), Mouse.Text(TEXT("DescriptionNote")), FString(TEXT("Write at least 50 characters (41 more).")));
    TestEqual(TEXT("and it is not sent"), Mouse.Text(TEXT("Title")), FString(TEXT("REPORT A BUG")));
    Mouse.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenTermsSayWhyTest, "BetaHub.ReportScreen.Widget.TermsSayWhy", BH_SCREEN_TEST_FLAGS)
bool FBHScreenTermsSayWhyTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    BH_ScreenTest::FOpenOptions Options;
    Options.bTermsRequired = true;
    if (!Screen.Open(*this, Options))
    {
        return false;
    }
    Screen.TypeInto(TEXT("DescriptionInput"), TEXT("The sword vanishes when I drop it on the bridge in the second level."));
    TestFalse(TEXT("no note before trying to send"), Screen.Shown(TEXT("TermsNote")));
    Screen.Press(EKeys::Enter, true);
    TestTrue(TEXT("trying to send says why"), Screen.Shown(TEXT("TermsNote")));
    TestEqual(TEXT("the terms"), Screen.Text(TEXT("TermsNote")), FString(TEXT("Accept the terms to send.")));
    TestFalse(TEXT("the description is long enough"), Screen.Shown(TEXT("DescriptionNote")));
    Screen.Press(EKeys::Down);
    Screen.Press(EKeys::Down);
    TestEqual(TEXT("on the terms"), Screen.Prompts(false)[2], FString(TEXT("Accept")));
    Screen.Press(EKeys::Enter);
    TestFalse(TEXT("accepted: the note goes"), Screen.Shown(TEXT("TermsNote")));
    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenBackAsksTest, "BetaHub.ReportScreen.Widget.BackAsksBeforeDiscarding", BH_SCREEN_TEST_FLAGS)
bool FBHScreenBackAsksTest::RunTest(const FString& Parameters)
{
    // In a holder, so closing shows as the form leaving it: a form outside a viewport gets no destruct.
    auto OpenHeld = [this](FScreen& Screen)
    {
        if (!Screen.Open(*this))
        {
            return false;
        }
        UBorder* Holder = NewObject<UBorder>(GetTransientPackage());
        Holder->SetContent(Screen.Widget);
        return true;
    };

    FScreen Empty;
    if (!OpenHeld(Empty))
    {
        return false;
    }
    Empty.Press(EKeys::Escape);
    TestNull(TEXT("nothing written: Esc closes"), Empty.Widget->GetParent());
    Empty.Close();

    FScreen Screen;
    if (!OpenHeld(Screen))
    {
        return false;
    }
    Screen.TypeInto(TEXT("DescriptionInput"), TEXT("Half a report, written and not sent yet."));
    Screen.Press(EKeys::Escape);
    TestNotNull(TEXT("the first Esc keeps the form"), Screen.Widget->GetParent());
    TestEqual(TEXT("and says what the next one does"), Screen.Prompts(false)[0], FString(TEXT("Press again to discard")));
    Screen.Press(EKeys::Down);
    TestEqual(TEXT("anything else takes it back"), Screen.Prompts(false)[0], FString(TEXT("Close")));
    Screen.Press(EKeys::Gamepad_FaceButton_Right);
    TestEqual(TEXT("B asks as Esc does"), Screen.Prompts(false)[0], FString(TEXT("Press again to discard")));
    Screen.Press(EKeys::Gamepad_FaceButton_Right);
    TestNull(TEXT("the second press closes"), Screen.Widget->GetParent());
    Screen.Close();

    FScreen Mouse;
    if (!OpenHeld(Mouse))
    {
        return false;
    }
    Mouse.TypeInto(TEXT("DescriptionInput"), TEXT("Half a report."));
    Mouse.ClickPrompt(false, 0);
    TestNotNull(TEXT("a click on Close asks too"), Mouse.Widget->GetParent());
    Mouse.ClickPrompt(false, 0);
    TestNull(TEXT("and the second click closes"), Mouse.Widget->GetParent());
    Mouse.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenLongWordsWrapTest, "BetaHub.ReportScreen.Widget.LongWordsWrap", BH_SCREEN_TEST_FLAGS)
bool FBHScreenLongWordsWrapTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    if (!Screen.Open(*this))
    {
        return false;
    }
    // A word wider than the field breaks inside it instead of scrolling the field sideways.
    // UE 5.3 has no getter for the policy, so it is read as the property it is.
    const FEnumProperty* Policy = FindFProperty<FEnumProperty>(UTextLayoutWidget::StaticClass(), TEXT("WrappingPolicy"));
    if (!TestNotNull(TEXT("wrapping policy property"), Policy))
    {
        return false;
    }
    for (const TCHAR* Name : {TEXT("DescriptionInput"), TEXT("StepsInput")})
    {
        const UMultiLineEditableText* Input = Screen.Find<UMultiLineEditableText>(Name);
        const int64 Value = Policy->GetUnderlyingProperty()->GetSignedIntPropertyValue(Policy->ContainerPtrToValuePtr<void>(Input));
        TestEqual(Name, static_cast<ETextWrappingPolicy>(Value), ETextWrappingPolicy::AllowPerCharacterWrapping);
    }
    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenPadTest, "BetaHub.ReportScreen.Widget.PadAndTheme", BH_SCREEN_TEST_FLAGS)
bool FBHScreenPadTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    BH_ScreenTest::FOpenOptions Options;
    Options.bTermsRequired = true;
    if (!Screen.Open(*this, Options))
    {
        return false;
    }

    // A pad press switches the glyphs; the d-pad moves focus like the arrows.
    Screen.Press(EKeys::Gamepad_DPad_Down);
    const UBH_PromptItemWidget* Write = Screen.Prompt(false, 2);
    const UHorizontalBox* Glyphs = Write ? Cast<UHorizontalBox>(Write->GetWidgetFromName(TEXT("Glyphs"))) : nullptr;
    const UBH_GlyphWidget* Glyph = Glyphs ? Cast<UBH_GlyphWidget>(Glyphs->GetChildAt(0)) : nullptr;
    if (TestNotNull(TEXT("glyph"), Glyph))
    {
        const UTextBlock* PadText = Cast<UTextBlock>(Glyph->GetWidgetFromName(TEXT("PadText")));
        TestEqual(TEXT("Xbox confirm glyph"), PadText->GetText().ToString(), FString(TEXT("A")));
        TestTrue(TEXT("pad shape shown"), Glyph->GetWidgetFromName(TEXT("Pad"))->GetVisibility() != ESlateVisibility::Collapsed);
        TestFalse(TEXT("key shape hidden"), Glyph->GetWidgetFromName(TEXT("Key"))->GetVisibility() != ESlateVisibility::Collapsed);
    }

    // Terms: required, so sending waits for them.
    TestTrue(TEXT("terms row shown"), Screen.Shown(TEXT("TermsRow")));
    Screen.Find<UMultiLineEditableText>(TEXT("DescriptionInput"))->SetText(
        FText::FromString(TEXT("The sword vanishes when I drop it on the bridge in the second level.")));
    Screen.Press(EKeys::Gamepad_DPad_Down);
    TestEqual(TEXT("terms prompts"), Screen.Prompts(false), TArray<FString>{TEXT("Close"), TEXT("Move"), TEXT("Accept"), TEXT("Read terms")});
    TestTrue(TEXT("send waits for the terms"), FMath::IsWithin(Screen.PromptOpacity(true, 0), 0.0f, 1.0f));
    Screen.Press(EKeys::Gamepad_FaceButton_Bottom);
    TestEqual(TEXT("accepted"), Screen.Prompts(false)[2], FString(TEXT("Withdraw")));

    // The shoulder buttons switch the tabs, and stand either side of them.
    const USizeBox* TabSlot = Screen.Find<USizeBox>(TEXT("TabsSlot"));
    const UUserWidget* Tabs = TabSlot ? Cast<UUserWidget>(TabSlot->GetContent()) : nullptr;
    const UHorizontalBox* Prev = Tabs ? Cast<UHorizontalBox>(Tabs->GetWidgetFromName(TEXT("PrevButton"))) : nullptr;
    const UBH_GlyphWidget* Bumper = Prev && Prev->GetChildrenCount() > 0 ? Cast<UBH_GlyphWidget>(Prev->GetChildAt(0)) : nullptr;
    if (TestNotNull(TEXT("a bumper left of the tabs"), Bumper))
    {
        TestEqual(TEXT("LB"), Cast<UTextBlock>(Bumper->GetWidgetFromName(TEXT("ChipText")))->GetText().ToString(), FString(TEXT("LB")));
    }
    Screen.Press(EKeys::Gamepad_RightShoulder);
    TestTrue(TEXT("RB opens the attachments"), Screen.Shown(TEXT("Preview")));
    Screen.Press(EKeys::Gamepad_LeftShoulder);
    TestFalse(TEXT("LB goes back to the report"), Screen.Shown(TEXT("Preview")));
    TestEqual(TEXT("send enabled"), Screen.PromptOpacity(true, 0), 1.0f);

    // Themes recolour the stylesheet's tokens.
    const FBH_ThemeColors Light = BH_ThemeRecipe::BuiltIn(EBH_BuiltInTheme::Light);
    Screen.Widget->SetTheme(Light);
    TestEqual(TEXT("title takes the light theme's text colour"),
              Screen.Find<UTextBlock>(TEXT("Title"))->GetColorAndOpacity().GetSpecifiedColor().ToFColorSRGB(), Light.Text);

    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenTabsTest, "BetaHub.ReportScreen.Widget.TabsAndFocus", BH_SCREEN_TEST_FLAGS)
bool FBHScreenTabsTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    BH_ScreenTest::FOpenOptions Options;
    Options.bTermsRequired = true;
    if (!Screen.Open(*this, Options))
    {
        return false;
    }
    // Focus order: type, description, steps, terms, then the screenshot and the log.
    auto Third = [&Screen]() { const TArray<FString> P = Screen.Prompts(false); return P.IsValidIndex(2) ? P[2] : FString(TEXT("<none>")); };

    // 2 opens the attachments tab, 1 comes back.
    Screen.Press(EKeys::Two);
    TestTrue(TEXT("2 opens the attachments"), Screen.Shown(TEXT("Preview")));
    TestEqual(TEXT("its tabs show the same report"), Screen.TabText(true, TEXT("ReportText")), FString(TEXT("REPORT A BUG")));
    Screen.Press(EKeys::One);
    TestFalse(TEXT("1 comes back to the report"), Screen.Shown(TEXT("Preview")));
    TestEqual(TEXT("on the attachment it showed"), Screen.Text(TEXT("CaptionLeft")).Left(10), FString(TEXT("SCREENSHOT")));

    // Tab goes on into the last attachment and round to the first field; Shift+Tab goes back.
    Screen.Press(EKeys::Tab, false, /*bShift*/ true);
    TestEqual(TEXT("Shift+Tab from the attachments reaches the terms"), Third(), FString(TEXT("Accept")));
    Screen.Press(EKeys::Tab);
    Screen.Press(EKeys::Tab);
    TestEqual(TEXT("Tab reaches the last attachment"), Screen.Text(TEXT("CaptionLeft")).Left(8), FString(TEXT("GAME LOG")));
    Screen.Press(EKeys::Tab);
    TestEqual(TEXT("and wraps to the type"), Third(), FString(TEXT("Bug or suggestion")));
    Screen.Press(EKeys::Tab, false, /*bShift*/ true);
    TestEqual(TEXT("Shift+Tab wraps back to the last attachment"), Screen.Text(TEXT("CaptionLeft")).Left(8), FString(TEXT("GAME LOG")));
    Screen.Press(EKeys::Tab);

    // Left and right choose the type.
    Screen.Press(EKeys::Right);
    TestEqual(TEXT("right picks suggestion"), Screen.TabText(false, TEXT("ReportText")), FString(TEXT("SUGGEST AN IDEA")));
    Screen.Press(EKeys::Left);
    TestEqual(TEXT("left picks bug"), Screen.TabText(false, TEXT("ReportText")), FString(TEXT("REPORT A BUG")));

    // From the type, Tab goes through the text fields to the terms and into the attachments.
    for (int32 i = 0; i < 3; ++i)
    {
        Screen.Press(EKeys::Tab);
    }
    TestEqual(TEXT("Tab reaches the terms"), Screen.Prompts(false), TArray<FString>{TEXT("Close"), TEXT("Move"), TEXT("Accept"), TEXT("Read terms")});
    Screen.Press(EKeys::Tab);
    TestEqual(TEXT("then the attachments"), Third(), FString(TEXT("Leave out")));

    // The checkbox includes or leaves out; a click on the rest of a row only selects it.
    if (UBH_AttachmentRowWidget* Shot = Screen.Row(0))
    {
        Shot->OnCheckClicked();
    }
    TestFalse(TEXT("the checkbox leaves out"), Screen.RowChecked(0));
    if (UBH_AttachmentRowWidget* Log = Screen.Row(1))
    {
        Log->OnClicked();
        Log->OnClicked();
    }
    TestTrue(TEXT("clicking a row twice changes nothing"), Screen.RowChecked(1));
    TestEqual(TEXT("it selects the row"), Screen.Text(TEXT("CaptionLeft")).Left(8), FString(TEXT("GAME LOG")));

    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHClassicFormTest, "BetaHub.ReportScreen.Widget.ClassicFormStillWorks", BH_SCREEN_TEST_FLAGS)
bool FBHClassicFormTest::RunTest(const FString& Parameters)
{
    // The classic form's widgets became optional for the report screen; its own asset must still bind them all.
    UWorld* World = BH_ScreenTest::AnyWorld();
    UClass* Class = LoadClass<UBH_ReportFormWidget>(nullptr, TEXT("/BetaHubBugReporter/BugReportForm.BugReportForm_C"));
    if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("BugReportForm asset"), Class))
    {
        return false;
    }
    UBH_ReportFormWidget* Form = CreateWidget<UBH_ReportFormWidget>(World, Class);
    for (UWidget* Bound : {static_cast<UWidget*>(Form->CloseButton), static_cast<UWidget*>(Form->BugReportCheckBox),
                           static_cast<UWidget*>(Form->SuggestionCheckBox), static_cast<UWidget*>(Form->BugDescriptionEdit),
                           static_cast<UWidget*>(Form->StepsToReproduceLabel), static_cast<UWidget*>(Form->StepsToReproduceEdit),
                           static_cast<UWidget*>(Form->IncludeGameplayVideoContainer), static_cast<UWidget*>(Form->IncludeVideoCheckbox),
                           static_cast<UWidget*>(Form->IncludeLogsCheckbox), static_cast<UWidget*>(Form->IncludeLogsContainer),
                           static_cast<UWidget*>(Form->IncludeScreenshotCheckbox), static_cast<UWidget*>(Form->SubmitButton),
                           static_cast<UWidget*>(Form->SubmitLabel)})
    {
        TestNotNull(TEXT("classic widget bound"), Bound);
    }
    UBH_PluginSettings* Settings = NewObject<UBH_PluginSettings>(GetTransientPackage());
    Form->Setup(Settings, nullptr, FString(), TEXT("LogTemp: Display: classic\n"), false);
    TestFalse(TEXT("not the report screen"), Form->IsA<UBH_ReportScreenWidget>());
    Form->MarkAsGarbage();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenMovePromptTest, "BetaHub.ReportScreen.Widget.MovePromptNotClickable", BH_SCREEN_TEST_FLAGS)
bool FBHScreenMovePromptTest::RunTest(const FString& Parameters)
{
    FScreen Screen;
    if (!Screen.Open(*this))
    {
        return false;
    }
    TestEqual(TEXT("compose prompts"), Screen.Prompts(false), TArray<FString>{TEXT("Close"), TEXT("Move"), TEXT("Write"), TEXT("Attachments")});
    TArray<EBH_Action> Clicked;
    for (const int32 Index : {0, 1})
    {
        Screen.Prompt(false, Index)->OnClicked = [&Clicked](EBH_Action Action) { Clicked.Add(Action); };
    }
    Screen.ClickPrompt(false, 1);
    TestEqual(TEXT("Move only names the arrow keys: a click does nothing"), Clicked.Num(), 0);
    Screen.ClickPrompt(false, 0);
    TestTrue(TEXT("other prompts still click"), Clicked.Num() == 1 && Clicked[0] == EBH_Action::Back);
    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenModuleRowsTest, "BetaHub.ReportScreen.Widget.ModuleRows", BH_SCREEN_TEST_FLAGS)
bool FBHScreenModuleRowsTest::RunTest(const FString& Parameters)
{
    // The network module, switched on by the game, with pings that answer at once.
    TStrongObjectPtr<UBH_ReportModules> Modules(NewObject<UBH_ReportModules>());
    UBH_NetworkModule* Network = NewObject<UBH_NetworkModule>(Modules.Get());
    Network->PingIcmp = [](const FString&, UBH_NetworkModule::FOnPing OnDone) { OnDone(true, 20.0); };
    Network->GetHttp = [](const FString&, UBH_NetworkModule::FOnHttp OnDone) { OnDone(false, 0.0, {}); };
    Modules->Add(Network);
    Modules->SetEnabled(UBH_NetworkModule::Id, true);
    Modules->Start(TEXT(""));
    Modules->FormOpened();

    BH_ScreenTest::FOpenOptions Options;
    Options.Modules = Modules.Get();
    FScreen Screen;
    if (!Screen.Open(*this, Options))
    {
        Modules->Stop();
        return false;
    }
    TestEqual(TEXT("the module's rows after the game's"), Screen.Find<UVerticalBox>(TEXT("Rows"))->GetChildrenCount(), 4);
    TestEqual(TEXT("network row"), Screen.RowText(2, TEXT("Name")), FString(TEXT("Network")));
    TestEqual(TEXT("location row"), Screen.RowText(3, TEXT("Name")), FString(TEXT("Location")));
    TestTrue(TEXT("included until the player leaves it out"), Screen.RowChecked(2) && Screen.RowChecked(3));
    TestEqual(TEXT("counted with the others"), Screen.Text(TEXT("GroupCount")), FString(TEXT("4 OF 4")));

    // BetaHub takes no custom fields with a suggestion: up to the type, right picks it.
    for (int32 i = 0; i < 4; ++i)
    {
        Screen.Press(EKeys::Up);
    }
    Screen.Press(EKeys::Right);
    TestEqual(TEXT("a suggestion now"), Screen.Text(TEXT("Title")), FString(TEXT("SUGGEST AN IDEA")));
    TestEqual(TEXT("a suggestion offers only the screenshot"), Screen.Find<UVerticalBox>(TEXT("Rows"))->GetChildrenCount(), 1);

    Screen.Close();
    Modules->Stop();
    return true;
}

// Named, not anonymous: unity builds merge this file with the other tests.
namespace BH_ScreenSendTest
{
    const TCHAR* LongEnough = TEXT("The sword vanishes when I drop it on the bridge in the second level.");

    /** BetaHub as the form sees it: records what it is asked, and answers when the test says so. */
    struct FBetaHub
    {
        TArray<FString> Calls;
        TFunction<void(const FBH_DraftResult&)> Draft;
        TArray<TFunction<void(const FString&)>> Uploads;

        void AnswerDraft()
        {
            FBH_DraftResult Result;
            Result.IssueId = TEXT("4821");
            Result.IssueUrl = TEXT("https://app.betahub.io/projects/pr-1/issues/g-4821");
            TFunction<void(const FBH_DraftResult&)> Done = MoveTemp(Draft);
            Done(Result);
        }

        /** Every upload, including those the report starts once the one before is done. */
        void AnswerUploads()
        {
            while (Uploads.Num() > 0)
            {
                TArray<TFunction<void(const FString&)>> Done = MoveTemp(Uploads);
                Uploads.Reset();
                for (TFunction<void(const FString&)>& Upload : Done)
                {
                    Upload(FString());
                }
            }
        }
    };

    class FClient : public IBH_IssueClient
    {
    public:
        explicit FClient(TSharedRef<FBetaHub> InBetaHub) : BetaHub(InBetaHub) {}

        virtual void CreateDraft(const FBH_ReportContent&, const TArray<FBH_ReportAttachment>&,
                                 TFunction<void(const FBH_DraftResult&)> OnDone) override
        {
            BetaHub->Calls.Add(TEXT("draft"));
            BetaHub->Draft = MoveTemp(OnDone);
        }
        virtual bool SupportsUploads() const override { return true; }
        virtual bool SupportsReporterEmail() const override { return true; }
        virtual void Upload(const FBH_ReportAttachment& Attachment, TFunction<void(float)>, TFunction<void(const FString&)> OnDone) override
        {
            BetaHub->Calls.Add(TEXT("upload:") + Attachment.Id);
            BetaHub->Uploads.Add(MoveTemp(OnDone));
        }
        virtual void SetReporterEmail(const FString& Email, TFunction<void(const FString&)> OnDone) override
        {
            BetaHub->Calls.Add(TEXT("email:") + Email);
            OnDone(FString());
        }
        virtual void Publish(bool bEmailMyReport, TFunction<void(const FString&)> OnDone) override
        {
            BetaHub->Calls.Add(bEmailMyReport ? TEXT("publish:email") : TEXT("publish"));
            OnDone(FString());
        }

    private:
        TSharedRef<FBetaHub> BetaHub;
    };

    /** The form talks to BetaHub through Client instead of over HTTP. */
    void SendTo(FScreen& Screen, const TSharedRef<FBetaHub>& BetaHub)
    {
        Screen.Widget->MakeIssueClient = [BetaHub](EBH_ReportType, bool bAskForEmail) -> TSharedRef<IBH_IssueClient>
        {
            BetaHub->Calls.Add(bAskForEmail ? TEXT("client:asks") : TEXT("client:does-not-ask"));
            return MakeShared<FClient>(BetaHub);
        };
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenEmailOfferedTest, "BetaHub.ReportScreen.Widget.EmailOffered", BH_SCREEN_TEST_FLAGS)
bool FBHScreenEmailOfferedTest::RunTest(const FString& Parameters)
{
    using namespace BH_ScreenSendTest;
    // The default, as before: a sent bug asks for an email to hear when it is fixed.
    FScreen Screen;
    if (!Screen.Open(*this))
    {
        return false;
    }
    const TSharedRef<FBetaHub> BetaHub = MakeShared<FBetaHub>();
    SendTo(Screen, BetaHub);
    Screen.TypeInto(TEXT("DescriptionInput"), LongEnough);
    Screen.Press(EKeys::Enter, /*bControl*/ true);
    TestEqual(TEXT("the draft is asked for, by a client told the form asks"), FString::Join(BetaHub->Calls, TEXT(", ")),
              FString(TEXT("client:asks, draft")));
    BetaHub->AnswerDraft();
    TestTrue(TEXT("the email field"), Screen.Shown(TEXT("EmailField")));
    TestTrue(TEXT("its prompt"), Screen.Prompts(true).Contains(TEXT("Email me a link")));
    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenEmailNotAskedTest, "BetaHub.ReportScreen.Widget.EmailNotAsked", BH_SCREEN_TEST_FLAGS)
bool FBHScreenEmailNotAskedTest::RunTest(const FString& Parameters)
{
    using namespace BH_ScreenSendTest;
    BH_ScreenTest::FOpenOptions Options;
    Options.Configure = [](UBH_PluginSettings& Settings) { Settings.bAskForEmail = false; };
    FScreen Screen;
    if (!Screen.Open(*this, Options))
    {
        return false;
    }
    const TSharedRef<FBetaHub> BetaHub = MakeShared<FBetaHub>();
    SendTo(Screen, BetaHub);
    Screen.TypeInto(TEXT("DescriptionInput"), LongEnough);
    Screen.Press(EKeys::Enter, /*bControl*/ true);
    BetaHub->AnswerDraft();
    TestEqual(TEXT("sent"), Screen.Text(TEXT("LinkName")), FString(TEXT("Report link")));
    TestFalse(TEXT("no email field"), Screen.Shown(TEXT("EmailField")));
    TestFalse(TEXT("no email prompt"), Screen.Prompts(true).Contains(TEXT("Email me a link")));

    // The link is what the player keeps: it has the focus, and Enter copies it.
    Screen.Press(EKeys::Enter);
    TestEqual(TEXT("the link is copied"), Screen.Text(TEXT("LinkValue")), FString(TEXT("LINK COPIED")));

    BetaHub->AnswerUploads();
    Screen.Press(EKeys::Escape);
    TestEqual(TEXT("published without an email, none sent"), FString::Join(BetaHub->Calls, TEXT(", ")),
              FString(TEXT("client:does-not-ask, draft, upload:screenshot, upload:game-log, publish")));
    Screen.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHScreenAttachmentsUntickedTest, "BetaHub.ReportScreen.Widget.AttachmentsUnticked", BH_SCREEN_TEST_FLAGS)
bool FBHScreenAttachmentsUntickedTest::RunTest(const FString& Parameters)
{
    using namespace BH_ScreenSendTest;
    AddExpectedError(TEXT("StartRecording failed: GameViewport is null"), EAutomationExpectedErrorFlags::Contains, 0);
    UBH_GameRecorder* Recorder = NewObject<UBH_GameRecorder>(GetTransientPackage());
    TStrongObjectPtr<UBH_GameRecorder> KeepRecorder(Recorder);

    BH_ScreenTest::FOpenOptions Options;
    Options.Recorder = Recorder;
    Options.Configure = [](UBH_PluginSettings& Settings)
    {
        Settings.bIncludeScreenshotByDefault = false;
        Settings.bIncludeVideoByDefault = false;
        Settings.bIncludeGameLogByDefault = false;
    };
    FScreen Screen;
    if (!Screen.Open(*this, Options))
    {
        return false;
    }
    TestEqual(TEXT("screenshot, video and log"), Screen.Find<UVerticalBox>(TEXT("Rows"))->GetChildrenCount(), 3);
    TestTrue(TEXT("none ticked"), !Screen.RowChecked(0) && !Screen.RowChecked(1) && !Screen.RowChecked(2));
    TestEqual(TEXT("nothing goes along"), Screen.Text(TEXT("GroupCount")), FString(TEXT("0 OF 3")));

    // The player ticks the screenshot, and only that is sent.
    Screen.Press(EKeys::Down);
    Screen.Press(EKeys::Down);
    Screen.Press(EKeys::Enter);
    TestTrue(TEXT("ticked by the player"), Screen.RowChecked(0));
    const TSharedRef<FBetaHub> BetaHub = MakeShared<FBetaHub>();
    SendTo(Screen, BetaHub);
    Screen.TypeInto(TEXT("DescriptionInput"), LongEnough);
    Screen.Press(EKeys::Enter, /*bControl*/ true);
    BetaHub->AnswerDraft();
    TestEqual(TEXT("only the screenshot is uploaded"), FString::Join(BetaHub->Calls, TEXT(", ")), FString(TEXT("client:asks, draft, upload:screenshot")));
    BetaHub->AnswerUploads();
    // Closing restarts the recorder, which has no game viewport here: the expected error.
    Screen.Press(EKeys::Escape);
    Screen.Close();

    // Each kind on its own.
    Options.Configure = [](UBH_PluginSettings& Settings) { Settings.bIncludeGameLogByDefault = false; };
    FScreen LogOnly;
    if (!LogOnly.Open(*this, Options))
    {
        return false;
    }
    TestTrue(TEXT("screenshot and video ticked, log not"), LogOnly.RowChecked(0) && LogOnly.RowChecked(1) && !LogOnly.RowChecked(2));
    LogOnly.Close();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBHClassicFormUntickedTest, "BetaHub.ReportScreen.Widget.ClassicFormUnticked", BH_SCREEN_TEST_FLAGS)
bool FBHClassicFormUntickedTest::RunTest(const FString& Parameters)
{
    UWorld* World = BH_ScreenTest::AnyWorld();
    UClass* Class = LoadClass<UBH_ReportFormWidget>(nullptr, TEXT("/BetaHubBugReporter/BugReportForm.BugReportForm_C"));
    if (!TestNotNull(TEXT("world"), World) || !TestNotNull(TEXT("BugReportForm asset"), Class))
    {
        return false;
    }
    auto Ticked = [](const UBH_ReportFormWidget* Form)
    {
        return TArray<bool>{Form->IncludeScreenshotCheckbox->IsChecked(), Form->IncludeVideoCheckbox->IsChecked(),
                            Form->IncludeLogsCheckbox->IsChecked()};
    };

    UBH_PluginSettings* Settings = NewObject<UBH_PluginSettings>(GetTransientPackage());
    UBH_ReportFormWidget* Default = CreateWidget<UBH_ReportFormWidget>(World, Class);
    Default->Setup(Settings, nullptr, FString(), TEXT("LogTemp: Display: classic\n"), false);
    TestEqual(TEXT("ticked by default, as before"), Ticked(Default), TArray<bool>{true, true, true});
    Default->MarkAsGarbage();

    // A game's copy with the log unticked in the designer sends no more than before.
    UBH_ReportFormWidget* Copy = CreateWidget<UBH_ReportFormWidget>(World, Class);
    Copy->IncludeLogsCheckbox->SetIsChecked(false);
    Copy->Setup(Settings, nullptr, FString(), TEXT("LogTemp: Display: classic\n"), false);
    TestEqual(TEXT("an on setting leaves the designer's choice"), Ticked(Copy), TArray<bool>{true, true, false});
    Copy->MarkAsGarbage();

    Settings->bIncludeScreenshotByDefault = false;
    Settings->bIncludeVideoByDefault = false;
    Settings->bIncludeGameLogByDefault = false;
    UBH_ReportFormWidget* Unticked = CreateWidget<UBH_ReportFormWidget>(World, Class);
    Unticked->Setup(Settings, nullptr, FString(), TEXT("LogTemp: Display: classic\n"), false);
    TestEqual(TEXT("the settings untick them"), Ticked(Unticked), TArray<bool>{false, false, false});
    Unticked->MarkAsGarbage();
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
