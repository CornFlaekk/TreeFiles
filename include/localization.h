#pragma once
#include <string>

enum class Text {
    Previous, Next, Page, Navigation, Actions, System,
    MoveBinding, PageBinding, ExpandBinding, OpenBinding, DeleteBinding, ColorBinding, QuitBinding,
    Scan, Yes, No, BackgroundColor, ForegroundColor,
    Black, Red, Green, Yellow, Blue, Magenta, Cyan, White,
    DeletePrompt, Error, ColorsUnsupported, Usage, PageSizeError, LanguageError,
    UnknownOption, UsageHint, UnreadableDirectory, ConfigLoadWarning, ConfigSaveWarning,
    OpenPathError, OpenCommandError, Bytes, InvalidColorEvent,
    WarningsBinding, ScanWarnings, ScanDiagnostics, PressAnyKey, SizePartial, SizeUnavailable,
    RefreshBinding, EnterDirectoryBinding, ParentDirectoryBinding, ChangeRootBinding,
    PathPrompt, PathPromptHint, NavigationError,
    ScanRunning, ScanCancelling, ScanReplacing, ScanShowingSnapshot,
    ScanDirectories, ScanEntries, ScanBytes, ScanActionsDisabled,
    ScanCancelledStatus, ScanFailedStatus, CancelScanBinding,
    SortKeyError, SortOrderError, InvalidSortEvent,
    SortBinding, SortLabel, SortSize, SortName, SortMtime,
    MoreBinding, LessBinding,
    FilterBinding, FilterLabel, FilterNamePrompt, FilterExtensionPrompt, FilterHint,
    FilterTextError, FilterExtensionError, InvalidFilterEvent,
    ExportFormatError, ExportModeError, ExportDirectoryError, ExportOutputRequired,
    ExportOptionError, ExportWriteError,
    TrashPrompt, PermanentDeletePrompt,
    Count
};

bool set_language(const std::string& code);
const char* language_code();
const char* text(Text key);
