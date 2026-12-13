; The Windows installer: makensis -DVERSION=x.y.z -DFROM=<folder> -DOUT=<file> windows.nsi
; For one user, so it needs no administrator. The place is fixed: the uninstaller deletes the
; whole folder, which must never be one with other things in it. Cards and settings are kept.
Unicode true
!include "MUI2.nsh"

!define NAME "Almanac Desktop"
!define EXE "almanac-desktop.exe"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\AlmanacDesktop"

Name "${NAME}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\${NAME}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
ShowInstDetails nevershow

!define MUI_ICON "..\assets\icon.ico"
!define MUI_UNICON "..\assets\icon.ico"
!define MUI_WELCOMEPAGE_TEXT "This installs ${NAME} ${VERSION} for you on this computer.$\r$\n$\r$\nIt is free software under the GNU General Public License, with no warranty."
!define MUI_FINISHPAGE_RUN "$INSTDIR\${EXE}"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section
    StrCpy $INSTDIR "$LOCALAPPDATA\Programs\${NAME}" ; also when started with /D=
    ; The version before: all of it goes, or a library it no longer uses would stay.
    IfFileExists "$INSTDIR\${EXE}" 0 fresh
        ClearErrors
        Delete "$INSTDIR\${EXE}"
        IfErrors 0 +4
            MessageBox MB_ICONEXCLAMATION "${NAME} is open. Close it, then start this again." /SD IDOK
            SetErrorLevel 2
            Quit
        RMDir /r "$INSTDIR"
    fresh:
    SetOutPath "$INSTDIR"
    File /r "${FROM}\*"
    WriteUninstaller "$INSTDIR\uninstall.exe"
    CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\${EXE}"
    WriteRegStr HKCU "${UNKEY}" "DisplayName" "${NAME}"
    WriteRegStr HKCU "${UNKEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNKEY}" "DisplayIcon" "$INSTDIR\${EXE}"
    WriteRegStr HKCU "${UNKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
    WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    ClearErrors
    Delete "$INSTDIR\${EXE}" ; first: it says whether this is our folder, and not in use
    IfErrors 0 +4
        MessageBox MB_ICONEXCLAMATION "${NAME} is open. Close it, then start this again." /SD IDOK
        SetErrorLevel 2
        Quit
    RMDir /r "$INSTDIR"
    Delete "$SMPROGRAMS\${NAME}.lnk"
    DeleteRegKey HKCU "${UNKEY}"
SectionEnd
