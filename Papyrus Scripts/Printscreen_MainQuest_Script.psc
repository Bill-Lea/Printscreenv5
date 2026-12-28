
Scriptname Printscreen_MainQuest_script extends Quest

Import StringUtil
Import Debug
Import Utility
Import Input
Import UI

; ==============================================================================
; VERSION
; ==============================================================================
; Filled from the DLL (Printscreen_Formula_script.GetVersion) by RefreshVersion()
; on OnInit and on every load, so it always matches the loaded Printscreen.dll.
; Other scripts read MainQuest.Version instead of calling the native themselves.
String Property Version = "" Auto Hidden

Function RefreshVersion()
    Version = Printscreen_Formula_script.GetVersion()
    if (Version == "")
        Version = "unknown (Printscreen.dll not loaded)"
    endif
EndFunction

; ==============================================================================
; IMAGE CONFIGURATION
; ==============================================================================
String Property Path = "C:/Pictures" Auto
String Property ImageType = "PNG" Auto
float  Property JPG_Compression = 90.0 Auto
float  Property Duration = 5.0 Auto
float  Property Fps = 15.0 Auto
int    Property LoopCount = 0 Auto
int    Property Compression = 9 Auto          ; PNG zlib level 0-9
int    Property DeltaMode = 0 Auto           ; 0=off (full frames), 1=region extraction, 2=true delta (with transparency)
String Property Tif_Mode = "UNCOMPRESSED" Auto
String Property DDS_Mode = "UNCOMPRESSED" Auto
String Property Mode = "UNCOMPRESSED" Auto     ; General compression mode for supported formats (e.g. BC7 for DDS, or GIF quantization)
; ==============================================================================
; VIDEO CONFIGURATION — mirrors VideoCaptureConfig.h
; ==============================================================================
float  Property VideoDuration       = 10.0 Auto   ; 1.0 – 120.0 seconds
int    Property TargetResolution    = 0    Auto    ; 0=Native, 1=720p, 2=1080p, 3=1440p, 4=4K
int    Property VideoFrameRate      = 30   Auto    ; 30 or 60
int    Property QualityPreset       = 2    Auto    ; 0=Low,1=Medium,2=High,3=VeryHigh,4=Custom
int    Property VideoBitrate        = 8000 Auto    ; kbps (Custom preset only)
float  Property KeyframeInterval    = 2.0  Auto    ; 0.5 – 10.0 seconds
int    Property EncoderPreference   = 0    Auto    ; 0=Auto,1=PreferHW,2=ForceSW
int    Property RateControl         = 1    Auto    ; 0=CBR,1=VBR,2=CQP
int    Property VideoContainer      = 0    Auto    ; 0=MP4
  ;  string jsonkey = ""
; ==============================================================================
; UI / HOTKEY
; ==============================================================================
bool Property Menu = true Auto      ; hide HUD/menus during capture (passed to TakePhoto)
int  Property Key_TakePhoto = 14 Auto

; ==============================================================================
; PANORAMA (spec 21.3) - persisted in the JSON file. Missing keys take their
; defaults individually; they are NOT in jsonComplete(), so upgrading never
; resets an existing user's settings.
; ==============================================================================
Float  Property PanoramaHorizontal   = 180.0 Auto   ; degrees, 1-360
Float  Property PanoramaVertical     = 90.0  Auto   ; degrees, 1-180
Float  Property PanoramaFOV          = 0.0   Auto   ; 0 = use the game's FOV
Float  Property PanoramaOverlap      = 30.0  Auto   ; percent, 10-90
Int    Property PanoramaProjection   = 0     Auto   ; 0 equirect, 1 cylindrical, 2 rectilinear
Int    Property PanoramaOutputWidth  = 8192  Auto   ; 2048/4096/8192/16384/32768
Int    Property PanoramaPreset       = 1     Auto   ; MCM preset index (5 = custom)
String Property PanoramaImageType    = "PNG" Auto   ; PNG, JPG, TIF, BMP
Bool   Property PanoramaKeepSources  = False Auto
; DEPRECATED (M2.2): content-aware edge fill was removed. The property is
; kept only so old PrintScreen.json files load; the value is never used.
Bool   Property PanoramaEdgeFill     = False Auto
; The world is always frozen during a panorama (see StartPanorama). It is not a
; setting: a saved "PanoramaFreezeSim" value in an old PrintScreen.json is ignored.
Int    Property Key_TakePanorama     = -1    Auto   ; unbound by default


; ==============================================================================
; JSON PERSISTENCE
; ==============================================================================
bool   Property UseJsonFile = true Auto
String Property jsonFilename = "PrintScreen" Auto

; ==============================================================================
; INTERNAL STATE
; ==============================================================================
bool   Property bConfigOpen = false Auto Hidden
bool   Property IsLatentScreenshotActive = false Auto Hidden
bool   Property IsStartingCapture = false Auto Hidden
String Property Result = "Ready" Auto Hidden
int    Property Shots = 0 Auto Hidden

float _CaptureStartRealTime = 0.0
float LastKeyPressTime = 0.0
; Sequence number of the capture we are waiting on (0 = none). TakePhoto
; returns "Started:<seq>"; the PrintScreenComplete event echoes it back in
; numArg so a late event from an earlier capture can be told apart and ignored.
int   _CaptureSeq = 0
; Sequence of the panorama we are waiting on (0 = none); see OnPanoramaComplete.
int   _PanoramaSeq = 0
float LastPanoramaKeyTime = 0.0

; ==============================================================================
; INITIALIZATION
; ==============================================================================
Function InitializePrintscreen()
    RefreshVersion()
    ; TARGETED unregistration only -- do NOT use UnregisterForAllKeys() /
    ; UnregisterForAllModEvents() here. Printscreen_MCM_script (SKI_ConfigBase)
    ; is attached to THIS SAME quest, and the "ForAll" calls act on the whole
    ; quest/form handle, so they also wiped SkyUI's own
    ; "SKICP_configManagerReady" registration on the shared quest. With the C++
    ; plugin now driving InitializePrintscreen reliably (and early) on every
    ; load, that scorched-earth reset raced with SkyUI and the MCM stopped
    ; registering -- the Papyrus log showed the menu "INITIALIZED" but never
    ; "Registered PrintScreen at MCM". Unregister only PrintScreen's OWN key and
    ; mod event, by name, so sibling scripts on the quest (the MCM) keep theirs.
    UnregisterForKey(Key_TakePhoto)
    UnregisterForModEvent("PrintScreenComplete")
    if (Key_TakePanorama > 0)
        UnregisterForKey(Key_TakePanorama)
    endif
    UnregisterForModEvent("PrintScreenPanoramaComplete")
    _PanoramaSeq = 0
    LastPanoramaKeyTime = 0.0
    ; reset stale capture state before re-registering
    _ResetCaptureState()
    ; LastKeyPressTime is baked into the save, but GetCurrentRealTime() resets
    ; to 0 every game launch. A save from a long session makes the OnKeyUp
    ; debounce difference negative — swallowing every key press — until the
    ; new session outlasts the stale timestamp. Reset it on every load.
    LastKeyPressTime = 0.0
    ; A crash/quit while the MCM was open leaves bConfigOpen stuck true in
    ; the save, and OnKeyUp ignores every key press while it is set. Clear
    ; it on every load so a stale flag can never permanently eat the hotkey.
    bConfigOpen = false
    RegisterForKey(Key_TakePhoto)
    ;Register for the completion event in case it was missed during capture
    RegisterForModEvent("PrintScreenComplete", "OnPrintScreenComplete")
    _RegisterPanorama()
    ; Was a Debug.MessageBox — far too intrusive for something that now runs
    ; on every single game load (the OnPlayerLoadGame wiring is fixed).
    Debug.Notification("PrintScreen " + Version + " re-initialized")
EndFunction

Event OnPlayerLoadGame()
    ; Force-reset screenshot state on any load (death respawn, manual reload)
    _ResetCaptureState()
    Result = "Ready"
    ; Re-initialize hotkey and event registration
    InitializePrintscreen()
EndEvent


Event OnInit()
    RefreshVersion()

    bool allOK = true
    if (SKSE.GetVersion() == 0)
        Debug.MessageBox("ERROR: SKSE not detected.")
        allOK = false
    endif
    if (allOK)
    ; So here we need to check that the json file exists is valid Json and is
    ;a complete file. If not write out default values else read jason and validate it.
        if (UseJsonFile)
            If(!CheckJson() || !jsonComplete())
                writeJson()
            else
                readjson()
                validateAll()
            Endif
        Endif                                                                          
        RegisterForKey(Key_TakePhoto)
        RegisterForModEvent("PrintScreenComplete", "OnPrintScreenComplete")
        _RegisterPanorama()
        Debug.Notification("PrintScreen " + Version + " initialized (event-driven)")
    endif
EndEvent
;****************************** Helper functions **************************************

; --- Write all config to JSON -------------------------------------------------

Function WriteJson()
    ; Image
    Printscreen_JSON_script.SetStringValue(jsonFilename, "Path", Path)
    Printscreen_JSON_script.SetStringValue(jsonFilename, "ImageType", ImageType)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "JPG_Compression", JPG_Compression)
    Printscreen_JSON_script.SetStringValue(jsonFilename, "Mode", Mode)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "Duration", Duration)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "Fps", Fps)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "LoopCount", LoopCount)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "Compression", Compression)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "DeltaMode", DeltaMode)
    Printscreen_JSON_script.SetStringValue(jsonFilename, "Tif_Mode", Tif_Mode)
    Printscreen_JSON_script.SetStringValue(jsonFilename, "DDS_Mode", DDS_Mode)

    ; Video
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "VideoDuration", VideoDuration)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "TargetResolution", TargetResolution)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "VideoFrameRate", VideoFrameRate)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "QualityPreset", QualityPreset)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "VideoBitrate", VideoBitrate)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "KeyframeInterval", KeyframeInterval)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "EncoderPreference", EncoderPreference)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "RateControl", RateControl)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "VideoContainer", VideoContainer)

    ; UI
    Printscreen_JSON_script.SetIntValue(jsonFilename, "Menu", Menu as int)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "Key_TakePhoto", Key_TakePhoto)
    ; Panorama (spec 21.3) - bools stored as ints, like Menu
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "PanoramaHorizontal", PanoramaHorizontal)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "PanoramaVertical", PanoramaVertical)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "PanoramaFOV", PanoramaFOV)
    Printscreen_JSON_script.SetFloatValue(jsonFilename, "PanoramaOverlap", PanoramaOverlap)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "PanoramaProjection", PanoramaProjection)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "PanoramaOutputWidth", PanoramaOutputWidth)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "PanoramaPreset", PanoramaPreset)
    Printscreen_JSON_script.SetStringValue(jsonFilename, "PanoramaImageType", PanoramaImageType)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "PanoramaKeepSources", PanoramaKeepSources as int)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "PanoramaEdgeFill", PanoramaEdgeFill as int)
    Printscreen_JSON_script.SetIntValue(jsonFilename, "Key_TakePanorama", Key_TakePanorama)

    Printscreen_JSON_script.Save(jsonFilename)
    Debug.Notification("PrintScreen: Config saved to JSON") 
EndFunction

; --- Read all config from JSON with validation --------------------------------

Function ReadJson()
  ; Image
    Path = Printscreen_JSON_script.GetStringValue(jsonFilename,"Path")
    ImageType= Printscreen_JSON_script.GetStringValue(jsonFilename, "ImageType")
    JPG_Compression = Printscreen_JSON_script.GetFloatValue(jsonFilename, "JPG_Compression", -1.0)
    Mode = Printscreen_JSON_script.GetStringValue(jsonFilename, "Mode")
    Duration = Printscreen_JSON_script.GetFloatValue(jsonFilename, "Duration", -1.0)
    FPS = Printscreen_JSON_script.GetFloatValue(jsonFilename, "Fps", -1.0)
    LoopCount = Printscreen_JSON_script.GetIntValue(jsonFilename, "LoopCount", -1)
    Compression = Printscreen_JSON_script.GetIntValue(jsonFilename, "Compression", -1)
    DeltaMode = Printscreen_JSON_script.GetIntValue(jsonFilename, "DeltaMode", -1)
    TIF_Mode =Printscreen_JSON_script.GetStringValue(jsonFilename, "Tif_Mode")
    DDS_Mode = Printscreen_JSON_script.GetStringValue(jsonFilename, "DDS_Mode")

    ; Video
    VideoDuration = Printscreen_JSON_script.GetFloatValue(jsonFilename, "VideoDuration", -1.0)
    TargetResolution = Printscreen_JSON_script.GetIntValue(jsonFilename, "TargetResolution", -1)
    VideoFrameRate = Printscreen_JSON_script.GetIntValue(jsonFilename, "VideoFrameRate", -1)
    QualityPreset = Printscreen_JSON_script.GetIntValue(jsonFilename, "QualityPreset", -1)
    VideoBitrate = Printscreen_JSON_script.GetIntValue(jsonFilename, "VideoBitrate", -1)
    KeyframeInterval = Printscreen_JSON_script.GetFloatValue(jsonFilename, "KeyframeInterval", -1.0)
    EncoderPreference = Printscreen_JSON_script.GetIntValue(jsonFilename, "EncoderPreference", -1)
     RateControl = Printscreen_JSON_script.GetIntValue(jsonFilename, "RateControl", -1)
    VideoContainer = Printscreen_JSON_script.GetIntValue(jsonFilename, "VideoContainer")

    ; UI
    ; Menu is a Bool property and cannot carry the -1 sentinel (-1 as Bool
    ; is true), so "absent or wrong type" is resolved here rather than in
    ; Validate_Menu().
    int menuRead = Printscreen_JSON_script.GetIntValue(jsonFilename, "Menu", -1)
    if(menuRead < 0)
        Menu = true                                 ; property default
    else
        Menu = menuRead as BOOL
    endif

    Key_TakePhoto = Printscreen_JSON_script.GetIntValue(jsonFilename, "Key_TakePhoto", -1)

    ; Panorama: each missing key keeps its default on its own (spec 21.3).
    ReadPanoramaJson()

    Debug.Notification("PrintScreen: Config loaded from JSON ") 
EndFunction

; Re-reads the settings file on request (MCM "Reload settings file"). OnInit
; is the only automatic reader and runs once per playthrough, so without this
; hand edits never reach an existing save. Changes nothing and returns false
; when the file is missing, unreadable or incomplete.
bool Function ReloadSettingsFile()
    if (!Printscreen_JSON_script.JsonExists(jsonFilename) || !Printscreen_JSON_script.IsGood(jsonFilename))
        return false
    endif
    if (!jsonComplete())
        return false
    endif
    ; Release the old hotkeys first: ReadJson may change both.
    UnregisterForKey(Key_TakePhoto)
    if (Key_TakePanorama > 0)
        UnregisterForKey(Key_TakePanorama)
    endif
    ReadJson()
    ValidateAll()
    RegisterForKey(Key_TakePhoto)
    if (Key_TakePanorama > 0)
        RegisterForKey(Key_TakePanorama)
    endif
    return true
EndFunction

 bool Function CheckJson()

if(Printscreen_JSON_script.JsonExists(jsonfilename))
    if(Printscreen_JSON_script.isGood(JsonFileName))
        Debug.Notification("PrintScreen: JSON file exists and is valid")
        return true
    else
        Debug.Notification("PrintScreen: JSON file exists but is corrupted or invalid")
        return false
    endif
else
    Debug.Notification("PrintScreen: JSON file does not exist") 
    return false
endif 
EndFunction


; Returns TRUE only when every expected key is present in the JSON file.
; BUG FIX: this was inverted (returned true when a key was MISSING). While
; the HasIntValue("Mode") type mismatch existed the inversion was masked
; (the function always returned true); once Mode was corrected to
; HasStringValue the inversion went live and OnInit took the writeJson()
; branch for every COMPLETE file — overwriting the saved config (e.g.
; ImageType="AGIF") with script defaults ("PNG") instead of reading it.
; Also added the previously-unchecked "Path" key.
bool function jsonComplete()
if(!Printscreen_JSON_script.HasStringValue(jsonfilename,"Path" ) ||  !Printscreen_JSON_script.HasStringValue(jsonfilename,"ImageType" ) ||  !Printscreen_JSON_script.HasFloatValue(jsonfilename,"JPG_Compression" ) ||  !Printscreen_JSON_script.HasStringValue(jsonfilename,"Mode" ) ||  !Printscreen_JSON_script.HasFloatValue(jsonfilename,"Duration" ) ||  !Printscreen_JSON_script.HasFloatValue(jsonfilename,"Fps" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"LoopCount" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"Compression" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"DeltaMode" ) ||  !Printscreen_JSON_script.HasStringValue(jsonfilename,"Tif_Mode" ) ||  !Printscreen_JSON_script.HasStringValue(jsonfilename,"DDS_Mode" ) ||  !Printscreen_JSON_script.HasFloatValue(jsonfilename,"VideoDuration" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"TargetResolution" ) ||  !Printscreen_JSON_script.HasINTValue(jsonfilename,"VideoFrameRate" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"QualityPreset" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"VideoBitrate" ) ||  !Printscreen_JSON_script.HasFloatValue(jsonfilename,"KeyframeInterval" ) ||  !Printscreen_JSON_script.HasINTValue(jsonfilename,"EncoderPreference" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename, "RateControl") ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"VideoContainer" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"Menu" ) ||  !Printscreen_JSON_script.HasIntValue(jsonfilename,"Key_TakePhoto" ) )
return false
else
return true
endif
EndFunction

;validate functions
function validate_path()
    if(!Printscreen_Formula_script.CheckPath(Path))
        Debug.Notification("Invalid screenshot path. Path set to C:/Pictures")
        Path = "C:/Pictures"
    endif 
endfunction 
Function Validate_ImageType()
    If(Imagetype == "png" || Imagetype == "PNG")
        ImageType = "PNG"
    elseif(Imagetype == "BMP" || Imagetype == "bmp")
        ImageType = "BMP"
    elseif(Imagetype == "JPEG" || Imagetype == "JPG" || Imagetype == "jpg" || Imagetype == "jpeg")
        ImageType = "JPG"
    elseif(ImageType == "GIF" || ImageType == "gif")
        ImageType = "GIF"
    elseif(Imagetype == "TIF" || Imagetype == "TIFF" || Imagetype == "tif" || Imagetype == "tiff")
        ImageType = "TIF"
    Elseif(ImageType == "DDS" || ImageType == "dds")
        ImageType = "DDS"
    elseif(ImageType == "AGIF" || ImageType == "agif")
        ImageType= "AGIF"
    elseif(ImageType=="APNG"||ImageType=="apng")
        ImageType = "APNG"
    Elseif(ImageType == "H264")
        return
    else
    Debug.Notification("Invalid ImageType. ImageType set to PNG")
        ImageType = "PNG"
    endif 
EndFunction

Function Validate_JPG_Compression()
    if(JPG_Compression < 0.0)                   ; absent or wrong type in JSON
        JPG_Compression = 90.0                 ; property default
        return
    endif
    if(JPG_Compression < 1.0)
        JPG_Compression = 1.0
    elseif(JPG_Compression > 100.0)
        JPG_Compression = 100.0
    endif
EndFunction

Function Validate_Mode()
    if(Mode != "UNCOMPRESSED" && Mode != "BC1" && Mode != "BC2" && Mode != "BC3" &&  Mode != "BC4" && Mode != "BC5" && Mode != "BC6H" && Mode != "BC7_SLOW" &&  Mode != "BC7_NORMAL" && Mode != "BC7_FAST" && Mode != "RLE" && Mode != "LZW" && Mode != "ZIP")
        Mode = "UNCOMPRESSED"
    Endif
EndFunction

Function Validate_Duration()
    if(Duration < 0.0)                   ; absent or wrong type in JSON
        Duration = 5.0                 ; property default
        return
    endif
if(duration <=0 || Duration>15)
    if(Duration < 1.0)
        Duration = 1.0              
    elseif(Duration > 15.0)
        Duration = 15.0
    endif
Endif
EndFunction

Function Validate_Fps()
    if(Fps < 0.0)                   ; absent or wrong type in JSON
        Fps = 15.0                 ; property default
        return
    endif
If(FPS == 0 || Fps < 1.0)
Fps=15.0
Endif
EndFunction

Function Validate_LoopCount()
    if(LoopCount == -1)                   ; absent or wrong type in JSON
        LoopCount = 0                 ; property default
        return
    endif
if(LoopCount<0 || Loopcount > 20)
LoopCount = 0
EndIf
EndFunction

Function Validate_Compression()
    if(Compression == -1)                   ; absent or wrong type in JSON
        Compression = 9                 ; property default
        return
    endif
    if(Compression < 0)
        Compression = 0
    elseif(Compression > 9)
        Compression = 9
    endif
EndFunction

Function Validate_DeltaMode()
    if(DeltaMode == -1)                   ; absent or wrong type in JSON
        DeltaMode = 0                 ; property default
        return
    endif
    if(DeltaMode < 0)
        DeltaMode = 0
    elseif(DeltaMode > 2)
        DeltaMode = 2
    endif
EndFunction

Function Validate_Tif_Mode()
    if(Tif_Mode != "RLE" && Tif_Mode != "LZW" && Tif_Mode != "ZIP")
        Tif_Mode = "UNCOMPRESSED"
    endif
EndFunction

Function Validate_DDS_Mode()
  String[] validModes = new String[10]
    validModes[0] = "UNCOMPRESSED"
    validModes[1] = "BC7_FAST"
    validModes[2] = "BC1"
    validModes[3] = "BC2"
    validModes[4] = "BC3"
    validModes[5] = "BC4"
    validModes[6] = "BC5"
    validModes[7] = "BC6H"
    validModes[8] = "BC7_SLOW"
    validModes[9] = "BC7_NORMAL"
    int i = 0
    while i < 10
        if DDS_Mode == validModes[i]
            return
        endif
        i += 1
    endwhile
    ;if you get here, the mode is invalid, so default to BC1
    DDS_Mode = "UNCOMPRESSED"
EndFunction

Function Validate_VideoDuration()
    if(VideoDuration < 0.0)                   ; absent or wrong type in JSON
        VideoDuration = 10.0                 ; property default
        return
    endif
If(VideoDuration <= 0.0 || VideoDuration > 120.0)
VideoDuration =15.0
endif
EndFunction

Function Validate_TargetResolution()
    if(TargetResolution == -1)                   ; absent or wrong type in JSON
        TargetResolution = 0                 ; property default
        return
    endif
If(TargetResolution==0 || TargetResolution == 1 || TargetResolution == 2 || TargetResolution == 3|| TargetResolution == 4)
return
else
TargetResolution=0
endif
EndFunction

Function Validate_VideoFrameRate()
    if(VideoFrameRate == -1)                   ; absent or wrong type in JSON
        VideoFrameRate = 30                 ; property default
        return
    endif
If(VideoFrameRate == 30 || VideoFrameRate == 60)
return
else
VideoFrameRate = 30
return
EndIf
EndFunction

Function Validate_QualityPreset()
    if(QualityPreset == -1)                   ; absent or wrong type in JSON
        QualityPreset = 2                 ; property default
        return
    endif
if(QualityPreset==0 || QualityPreset == 1 || QualityPreset == 2  || QualityPreset==3 || QualityPreset == 4)
return
else
QualityPreset = 2
endif
EndFunction

Function Validate_VideoBitrate()
    if(VideoBitrate == -1)                   ; absent or wrong type in JSON
        VideoBitrate = 8000                 ; property default
        return
    endif
    if (QualityPreset == 4)  ; Custom preset — allow user-defined bitrate
        if (VideoBitrate < 1000)
            VideoBitrate = 1000
        elseif (VideoBitrate > 50000)
            VideoBitrate = 50000
        endif
    else
        VideoBitrate = 8000  ; Default for non-Custom presets
    endif
EndFunction

Function Validate_KeyframeInterval()
    if(KeyframeInterval < 0.0)                   ; absent or wrong type in JSON
        KeyframeInterval = 2.0                 ; property default
        return
    endif
if(KeyframeInterval < 0.5 || KeyframeInterval > 10.0)
KeyframeInterval= 2.0
endif
EndFunction

Function Validate_EncoderPreference()
    if(EncoderPreference == -1)                   ; absent or wrong type in JSON
        EncoderPreference = 0                 ; property default
        return
    endif
If(EncoderPreference == 0 || EncoderPreference == 1 || EncoderPreference == 2)
return
else
EncoderPreference = 0
endif
EndFunction

Function Validate_RateControl()
    if(RateControl == -1)                   ; absent or wrong type in JSON
        RateControl = 1                 ; property default
        return
    endif
if(RateControl == 0 || RateControl == 1 || RateControl ==2)
return
else
RateControl=1
Endif
EndFunction

Function Validate_VideoContainer()
VideoContainer = 0
Endfunction

Function Validate_Menu()
If(Menu == true || Menu == false)
return
else
Menu= true
Endif
EndFunction

Function Validate_Key_TakePhoto()
    if(Key_TakePhoto == -1)                   ; absent or wrong type in JSON
        Key_TakePhoto = 14                 ; property default
        return
    endif
if(!Printscreen_MAP_script.IsValidKeyCode(Key_TakePhoto))
    Debug.Notification("Invalid photo key. Key reset to Backspace")
    Key_TakePhoto = 14
endif
EndFunction

Function RecalculateFPS()
    if(Duration < 4.0)
        FPS = 15.0
        return
    elseif(Duration < 6.0)
        FPS = 12.0
        return
    elseif(Duration < 9.0)
        FPS = 10.0
        return
    elseif(Duration < 13.0)
        FPS = 8.0
        return
    else
        FPS = 6.0
        return
    endif
EndFunction

function ValidateAll()
validate_path()
Validate_ImageType()
Validate_JPG_Compression()
Validate_Mode()
Validate_Duration()
Validate_Fps()
Validate_LoopCount()
Validate_Compression()
Validate_DeltaMode()
Validate_Tif_Mode()
Validate_DDS_Mode()
Validate_VideoDuration()
Validate_TargetResolution()
Validate_VideoFrameRate()
Validate_QualityPreset()
Validate_VideoBitrate()
Validate_KeyframeInterval()
Validate_EncoderPreference()
Validate_RateControl()
Validate_VideoContainer()
Validate_Menu()
Validate_Key_TakePhoto()
Validate_PanoramaHorizontal()
Validate_PanoramaVertical()
Validate_PanoramaFOV()
Validate_PanoramaOverlap()
Validate_PanoramaProjection()
Validate_PanoramaOutputWidth()
Validate_PanoramaImageType()
Validate_Key_TakePanorama()
endFunction

; --- Panorama settings (spec 21.3) ------------------------------------------

Function ReadPanoramaJson()
    float f = Printscreen_JSON_script.GetFloatValue(jsonFilename, "PanoramaHorizontal", -1.0)
    if (f > 0.0)
        PanoramaHorizontal = f
    endif
    f = Printscreen_JSON_script.GetFloatValue(jsonFilename, "PanoramaVertical", -1.0)
    if (f > 0.0)
        PanoramaVertical = f
    endif
    f = Printscreen_JSON_script.GetFloatValue(jsonFilename, "PanoramaFOV", -1.0)
    if (f >= 0.0)
        PanoramaFOV = f
    endif
    f = Printscreen_JSON_script.GetFloatValue(jsonFilename, "PanoramaOverlap", -1.0)
    if (f > 0.0)
        PanoramaOverlap = f
    endif
    int i = Printscreen_JSON_script.GetIntValue(jsonFilename, "PanoramaProjection", -1)
    if (i >= 0)
        PanoramaProjection = i
    endif
    i = Printscreen_JSON_script.GetIntValue(jsonFilename, "PanoramaOutputWidth", -1)
    if (i > 0)
        PanoramaOutputWidth = i
    endif
    i = Printscreen_JSON_script.GetIntValue(jsonFilename, "PanoramaPreset", -1)
    if (i >= 0)
        PanoramaPreset = i
    endif
    String t = Printscreen_JSON_script.GetStringValue(jsonFilename, "PanoramaImageType", "")
    if (t != "")
        PanoramaImageType = t
    endif
    i = Printscreen_JSON_script.GetIntValue(jsonFilename, "PanoramaKeepSources", -1)
    if (i >= 0)
        PanoramaKeepSources = i as bool
    endif
    i = Printscreen_JSON_script.GetIntValue(jsonFilename, "PanoramaEdgeFill", -1)
    if (i >= 0)
        PanoramaEdgeFill = i as bool
    endif
    i = Printscreen_JSON_script.GetIntValue(jsonFilename, "Key_TakePanorama", -2)
    if (i >= -1)
        Key_TakePanorama = i
    endif
EndFunction

Function Validate_PanoramaHorizontal()
    if (PanoramaHorizontal < 1.0 || PanoramaHorizontal > 360.0)
        PanoramaHorizontal = 180.0
    endif
EndFunction

Function Validate_PanoramaVertical()
    if (PanoramaVertical < 1.0 || PanoramaVertical > 180.0)
        PanoramaVertical = 90.0
    endif
EndFunction

Function Validate_PanoramaFOV()
    if (PanoramaFOV < 0.0 || PanoramaFOV > 150.0)
        PanoramaFOV = 0.0
    endif
EndFunction

Function Validate_PanoramaOverlap()
    if (PanoramaOverlap < 10.0 || PanoramaOverlap > 90.0)
        PanoramaOverlap = 30.0
    endif
EndFunction

Function Validate_PanoramaProjection()
    if (PanoramaProjection < 0 || PanoramaProjection > 2)
        PanoramaProjection = 0
    endif
EndFunction

Function Validate_PanoramaOutputWidth()
    if (PanoramaOutputWidth < 512 || PanoramaOutputWidth > 32768)
        PanoramaOutputWidth = 8192
    endif
EndFunction

Function Validate_PanoramaImageType()
    if (PanoramaImageType != "PNG" && PanoramaImageType != "JPG" && PanoramaImageType != "TIF" && PanoramaImageType != "BMP")
        PanoramaImageType = "PNG"
    endif
EndFunction

Function Validate_Key_TakePanorama()
    if (Key_TakePanorama == -1)
        return                              ; unbound (default)
    endif
    if (Key_TakePanorama == Key_TakePhoto || !Printscreen_MAP_script.IsValidKeyCode(Key_TakePanorama))
        Debug.Notification("Invalid panorama key. Panorama key unbound")
        Key_TakePanorama = -1
    endif
EndFunction

; ==============================================================================
; CAPTURE LOGIC
; ==============================================================================

Function CaptureImage()

    Debug.Trace("PrintScreen: CaptureImage — type=" + ImageType + " mode=" + Mode)

    if (!Printscreen_Formula_script.CheckPath(Path))
        Debug.Notification("Invalid screenshot path!")
        IsStartingCapture = false
        return
    endif

    ; When Menu is true, the C++ native handles all UI hide/show itself (Scaleform flag).
    ; Papyrus-side HideHud/ShowHud calls are removed to prevent double-toggling.

    IsLatentScreenshotActive = true
    _CaptureStartRealTime = Utility.GetCurrentRealTime()

    ; -----------------------------------------------------------------------
    ; TakePhoto signature (V4): all image + video params always passed.
    ; C++ side reads only the params relevant to imgType.
    ; Parameter 8 = DeltaMode (0=off, 1=region, 2=true delta)
    ; Parameter 9 = Compression (PNG compression 0-9)
    ; Menu (hide HUD/menus) is the 19th parameter and must match the C++ binding exactly.
    ; -----------------------------------------------------------------------
    String startResult = Printscreen_Formula_script.TakePhoto( Path,  imageType,  jpg_Compression,  Mode,  Duration,  Fps, LoopCount,  DeltaMode, Compression,  VideoDuration,  TargetResolution, VideoFrameRate,  QualityPreset,  VideoBitrate,  KeyframeInterval,  EncoderPreference,  RateControl, VideoContainer, Menu)

    if (StringUtil.Find(startResult, "Started:") == 0)
        ; Accepted. Remember which capture we are waiting on; the completion
        ; event carries the same number. IsLatentScreenshotActive now holds
        ; the busy state on its own.
        _CaptureSeq = StringUtil.Substring(startResult, 8) as int
        IsStartingCapture = false
        ; Watchdog: if the completion event is ever lost, OnUpdate clears the
        ; stuck flags instead of leaving them for the next hotkey press.
        RegisterForSingleUpdate(_WatchdogTimeout())
        return
    elseif (startResult == "Previous capture cancelled")
        ; The plugin still had a worker running (our flags had been cleared
        ; without it finishing) and cancelled it instead of starting a new one.
        ; Its completion event will carry the old sequence and be ignored.
        Debug.Notification("Previous capture cancelled")
        _ResetCaptureState()
        return
    else
        ; "Error: ..." — one notification, via the common completion path.
        OnScreenshotCompleted(startResult)
        return
    endif
EndFunction

; ==============================================================================
; COMPLETION HANDLING
; ==============================================================================

Function OnScreenshotCompleted(String completionResult)
    Debug.Trace("PrintScreen: Completed — " + completionResult)
    Result = completionResult
    _ResetCaptureState()

    if (completionResult == "Success")
        Shots += 1
        if (ImageType == "H264")
            Debug.Notification("Video saved! Total: " + Shots)
        elseif (ImageType == "AGIF" || ImageType == "APNG")
            Debug.Notification("Animation saved! Total: " + Shots)
        else
            Debug.Notification("Screenshot saved! Total: " + Shots)
        endif
    elseif (completionResult == "Cancelled")
        Debug.Notification("Capture cancelled")
    else
        Debug.Notification("Capture: " + completionResult)
    endif

    ; UI restore is handled by C++ when Menu=true (via callback)
EndFunction

; ==============================================================================
; EVENT HANDLERS — Pure event-driven, no polling
; ==============================================================================

; Completion event from Bindings.cpp.
;   numArg = sequence * 10 + status      status: 0=success, 1=cancelled, 2=error
;   strArg = {"status":"...","seq":N,"message":"...","path":"..."}
; The outcome is read from numArg only. strArg is consulted just for the
; error text, so a path or message containing words like "Error" can never
; change how the event is classified.
Event OnPrintScreenComplete(string eventName, string strArg, float numArg, Form sender)
    int code   = numArg as int
    int status = code % 10
    int seq    = code / 10

    if (seq == 0 || seq != _CaptureSeq)
        ; Late event from an earlier capture (cancelled from the hotkey, or
        ; interrupted by a reload). That capture's state was already cleared;
        ; touching the flags now would clobber the capture that replaced it.
        Debug.Trace("PrintScreen: ignoring completion for capture #" + seq + " (waiting on #" + _CaptureSeq + "): " + strArg)
        return
    endif

    if (status == 0)
        OnScreenshotCompleted("Success")
    elseif (status == 1)
        OnScreenshotCompleted("Cancelled")
    else
        OnScreenshotCompleted(_ExtractMessage(strArg))
    endif
EndEvent

; Watchdog. Armed by CaptureImage for the expected capture length plus a
; margin; disarmed by _ResetCaptureState on every normal completion.
Event OnUpdate()
    if (!IsLatentScreenshotActive)
        return
    endif
    float elapsed = Utility.GetCurrentRealTime() - _CaptureStartRealTime

    ; Ask the plugin. A safe (non-forced) reset is refused while the worker
    ; is still alive, which means the capture is genuinely still running
    ; (slow BC7 or APNG encode) and we simply keep waiting. Any other answer
    ; means the session is idle and its completion event never reached us.
    String r = Printscreen_Formula_script.MYReset(false)
    if (r == "Cannot reset while active")
        Debug.Trace("PrintScreen: watchdog — capture #" + _CaptureSeq + " still running after " + elapsed + "s, re-arming")
        RegisterForSingleUpdate(30.0)
        return
    endif

    Debug.Trace("PrintScreen: watchdog — no completion event for capture #" + _CaptureSeq + " after " + elapsed + "s (" + r + ")")
    OnScreenshotCompleted("finished, but no completion report was received")
EndEvent



Event OnKeyUp(int theKey, float holdtime)
    if (Key_TakePanorama > 0 && theKey == Key_TakePanorama)
        _OnPanoramaKey()
        return
    endif
    if (theKey != Key_TakePhoto)
        return
    endif
    if (bConfigOpen || UI.IsTextInputEnabled() || Utility.IsInMenuMode())
        return
    endif

    ; Event-driven: use local state flag instead of polling Get_Result.
    ; If a capture is active, offer to cancel it.
    if (IsLatentScreenshotActive || IsStartingCapture)
        Debug.Notification("Cancelling...")
        Printscreen_Formula_script.Cancel()
        ; Clear our state now. The worker's cancelled event arrives with the
        ; sequence number we just dropped and OnPrintScreenComplete ignores it.
        ; UI restore handled by C++ callback when Menu=true
        _ResetCaptureState()
        return
    endif

    ; Debounce. Self-healing guard: if the real-time clock went backwards
    ; (save-baked LastKeyPressTime from a longer previous session), the
    ; stale value would debounce every press — clear it instead.
    float currentTime = Utility.GetCurrentRealTime()
    if (currentTime < LastKeyPressTime)
        LastKeyPressTime = 0.0
    elseif (currentTime - LastKeyPressTime < 0.75)
        return
    endif

    IsStartingCapture = true
    LastKeyPressTime = currentTime

    ; All params passed through TakePhoto; C++ uses what it needs per ImageType
    if (ImageType == "H264")
        Debug.Notification("Recording video...")
    else
        Debug.Notification("Taking screenshot...")
    endif
    CaptureImage()
EndEvent

; ==============================================================================
; HELPER FUNCTIONS
; ==============================================================================

; Clears every piece of per-capture state and disarms the watchdog. Called on
; completion, on cancel, on load, and when a start is rejected.
Function _ResetCaptureState()
    IsLatentScreenshotActive = false
    IsStartingCapture = false
    _CaptureStartRealTime = 0.0
    _CaptureSeq = 0
    UnregisterForUpdate()
EndFunction

; Expected capture length plus a generous margin, in real seconds. Only a
; lost completion event ever lets this expire; OnUpdate re-checks with the
; plugin before declaring the capture finished.
float Function _WatchdogTimeout()
    if (ImageType == "H264")
        return VideoDuration + 30.0
    elseif (ImageType == "GIF" || ImageType == "AGIF" || ImageType == "APNG")
        return Duration + 90.0            ; frames staged to disk, then a slow encode
    endif
    return 60.0                           ; stills; BC7_SLOW DDS can take a while
EndFunction

; Pulls the "message" value out of the completion JSON for the error
; notification. Falls back to the whole payload if the key is not found.
; (An escaped quote inside the message would end it early; the plugin's
; error strings do not contain quotes.)
String Function _ExtractMessage(String payload)
    String marker = "\"message\":\""      ; ("key" is a Papyrus script type; can't be a variable name)
    int start = StringUtil.Find(payload, marker)
    if (start < 0)
        return payload
    endif
    start += StringUtil.GetLength(marker)
    int stop = StringUtil.Find(payload, "\",", start)
    int stop2 = StringUtil.Find(payload, "\"}", start)
    if (stop < 0 || (stop2 >= 0 && stop2 < stop))
        stop = stop2
    endif
    if (stop < start)
        return payload
    endif
    return StringUtil.Substring(payload, start, stop - start)
EndFunction

; ==============================================================================
; PANORAMA (spec 21) - hotkey, start, completion event
; ==============================================================================

Function _RegisterPanorama()
    if (Key_TakePanorama > 0)
        RegisterForKey(Key_TakePanorama)
    endif
    RegisterForModEvent("PrintScreenPanoramaComplete", "OnPanoramaComplete")
EndFunction

; First press starts a panorama; a press while one is running cancels it.
Function _OnPanoramaKey()
    if (bConfigOpen || UI.IsTextInputEnabled() || Utility.IsInMenuMode())
        return
    endif
    float now = Utility.GetCurrentRealTime()
    if (now < LastPanoramaKeyTime)
        LastPanoramaKeyTime = 0.0
    elseif (now - LastPanoramaKeyTime < 0.75)
        return
    endif
    LastPanoramaKeyTime = now

    if (Printscreen_Formula_script.IsPanoramaBusy())
        Debug.Notification("Cancelling panorama...")
        Printscreen_Formula_script.CancelPanorama()
        return
    endif
    if (IsLatentScreenshotActive || IsStartingCapture)
        Debug.Notification("Wait for the current capture to finish")
        return
    endif
    StartPanorama()
EndFunction

; Starts a panorama with the saved settings. Returns true when accepted.
bool Function StartPanorama()
    if (!Printscreen_Formula_script.CheckPath(Path))
        Debug.Notification("Invalid screenshot path!")
        return false
    endif
    ; Last argument = FreezeSimulation: always True, the frames are taken one after another
    ; EdgeFill argument is DEPRECATED (M2.2): the fill was removed; the native
    ; side accepts and ignores it (kept for positional-signature compatibility).
    String r = Printscreen_Formula_script.TakePanorama(Path, PanoramaImageType, JPG_Compression, PanoramaHorizontal, PanoramaVertical, PanoramaFOV, PanoramaOverlap, PanoramaProjection, PanoramaOutputWidth, PanoramaKeepSources, False, True)
    if (StringUtil.Find(r, "Started:") == 0)
        _PanoramaSeq = StringUtil.Substring(r, 8) as int
        Debug.Notification("Panorama started - keep still until the camera stops")
        return true
    endif
    _PanoramaSeq = 0
    Debug.Notification("Panorama: " + r)
    return false
EndFunction

; Completion event (Bindings.cpp / PanoramaController):
;   numArg = seq * 10 + status   status: 0 success, 1 cancelled, 2 error, 3 success with warnings
;   strArg = {"status","seq","message","error","path","warnings":[...],...}
Event OnPanoramaComplete(string eventName, string strArg, float numArg, Form sender)
    int code   = numArg as int
    int status = code % 10
    int seq    = code / 10
    if (seq == 0 || seq != _PanoramaSeq)
        Debug.Trace("PrintScreen: ignoring panorama completion #" + seq + " (waiting on #" + _PanoramaSeq + "): " + strArg)
        return
    endif
    _PanoramaSeq = 0
    String msg = _ExtractMessage(strArg)
    if (status == 0)
        Shots += 1
        Debug.Notification(msg)
    elseif (status == 3)
        Shots += 1
        Debug.Notification(msg + " (with warnings - see the .json)")
    elseif (status == 1)
        Debug.Notification("Panorama cancelled")
    else
        Debug.Notification("Panorama failed: " + msg)
    endif
    Debug.Trace("PrintScreen: panorama #" + seq + " finished: " + strArg)
EndEvent

Function UpdatePanoramaHotkey(int newKey)
    if (Key_TakePanorama > 0)
        UnregisterForKey(Key_TakePanorama)
    endif
    Key_TakePanorama = newKey
    if (Key_TakePanorama > 0)
        RegisterForKey(Key_TakePanorama)
    endif
EndFunction

Function UpdateHotkey(int newKey)
    UnregisterForKey(Key_TakePhoto)
    Key_TakePhoto = newKey
    RegisterForKey(Key_TakePhoto)
EndFunction

Function SetConfigOpen(bool isOpen)
    bConfigOpen = isOpen
EndFunction

; Video/Animated duration clamping — called by MCM when ImageType changes

Function ClampDurationForVideoMode()
    if (VideoDuration > 120.0)
        VideoDuration = 120.0
        Debug.Notification("Video duration clamped to 120s")
    endif
EndFunction

Function ClampDurationForAnimatedMode()
    if (Duration > 15.0)
        Duration = 15.0
        Debug.Notification("Animated duration clamped to 15s")
    endif
EndFunction
