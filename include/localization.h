#pragma once
#include <string>

enum class Text {
    Previous, Next, Page,
    Scan, Yes, No, BackgroundColor, ForegroundColor,
    Black, Red, Green, Yellow, Blue, Magenta, Cyan, White,
    DeletePrompt, Error, ColorsUnsupported, Usage, PageSizeError, LanguageError,
    UnknownOption, UsageHint, UnreadableDirectory, ConfigLoadWarning, ConfigSaveWarning,
    OpenPathError, OpenCommandError, Bytes, InvalidColorEvent,
    ScanWarnings, ScanDiagnostics, PressAnyKey, SizePartial, SizeUnavailable,
    PathPrompt, PathPromptHint, NavigationError,
    ScanRunning, ScanCancelling, ScanReplacing, ScanShowingSnapshot,
    ScanDirectories, ScanEntries, ScanBytes, ScanActionsDisabled,
    ScanCancelledStatus, ScanFailedStatus, CancelScanBinding,
    SortKeyError, SortOrderError, InvalidSortEvent,
    SortLabel, SortSize, SortName, SortMtime,
    FilterLabel, FilterNamePrompt, FilterExtensionPrompt, FilterHint,
    FilterTextError, FilterExtensionError, InvalidFilterEvent,
    ExportFormatError, ExportModeError, ExportDirectoryError, ExportOutputRequired,
    ExportOptionError, ExportWriteError,
    TrashPrompt, PermanentDeletePrompt,
    KeyEnter, KeyBackspace, KeySpace, KeyDelete, KeyPages, KeyEnds,
    EnterAction, OpenAction, MoreEntriesAction, ParentAction, DeleteAction, SortAction, SearchAction,
    ClearSearchAction, WarningsAction, HelpAction, QuitAction,
    HelpMoving, HelpItems, HelpList, HelpHint,
    MoveAction, ScreenAction, EndsAction, UnfoldAction, FoldAction, ChangeRootAction, NextPageAction,
    PreviousPageAction, OpenWithSystemAction, ReverseAction, RefreshAction, ColorAction,
    ColorSample, ColorHint,
    LargestAction, TreeAction, MarkAction, UnmarkAction, MenuAction, DrivesAction,
    RevealAction, CopyPathAction, GoToFolderAction, ItemsLabel, MoreItems, FilesColumn, FilesLabel,
    NothingToShow, ClipboardError, StartTitle, CurrentFolder, UserFolder, FreeOf, StartHint,
    Count
};

bool set_language(const std::string& code);
const char* language_code();
const char* text(Text key);
