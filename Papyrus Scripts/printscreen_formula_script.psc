Scriptname Printscreen_Formula_script extends Quest

; ==============================================================================
; NATIVE FUNCTION DECLARATIONS - Core Capture Functions
; ==============================================================================

bool Function CheckPath(String path) Global Native

; TakePhoto — full V4 signature with video capture parameters.
; The final Menu parameter (hide HUD/menus during capture) MUST match the C++ binding.
; It has a default so older Papyrus call sites that pass only the original
; video parameters can still compile.
; Returns immediately with one of:
;   "Started:<seq>"              accepted; <seq> is this capture's sequence number
;   "Previous capture cancelled" a capture was still running and has been cancelled instead
;   "Error: ..."                 could not start
; Completion is notified via the PrintScreenComplete mod event:
;   numArg = seq * 10 + status   (status: 0=success, 1=cancelled, 2=error)
;   strArg = {"status":"...","seq":N,"message":"...","path":"..."}
; Compare seq against the value from "Started:<seq>" and ignore anything else.
; Parameter 8 (DeltaMode): 0=off (full frames), 1=region extraction, 2=true delta (with transparency)
; Parameter 9 (Compression): PNG compression 0-9
; (The former Optimize parameter was removed; Delta Mode 2 is what it used to mean.)
String Function TakePhoto(String Path, String imageType, float jpgCompression, String Mode, float Duration, float Fps, int LoopCount, int DeltaMode, int Compression, float VideoDuration, int TargetResolution, int VideoFrameRate, int QualityPreset, int VideoBitrate, float KeyframeInterval, int EncoderPreference, int RateControl, int VideoContainer, bool Menu = true) Global Native

;
String Function Cancel() Global Native

; Reset — force=true hard-aborts any active capture; force=false is a safe reset.
String Function MYReset(bool force = false) Global Native

; UI helpers exposed by Bindings.cpp.
bool Function IsGamePaused() Global Native

; DLL version string from CMake project(VERSION), e.g. "5.0.6".
; Returns "" if Printscreen.dll is not loaded.
String Function GetVersion() Global Native

; ==============================================================================
; PANORAMA (spec section 21) - Phase 8
; ==============================================================================
; Starts a panorama: capture -> stitch -> (optional edge fill) -> encode.
; Returns "Started:<seq>" or "Error: <CODE>: <reason>". The finished result
; arrives once in the PrintScreenPanoramaComplete mod event:
;   numArg = seq * 10 + status   (0 success, 1 cancelled, 2 error, 3 success with warnings)
;   strArg = JSON {"status","seq","message","error","path","metadata","folder","warnings",...}
; Output: <BasePath>\Panorama_YYYYMMDD_HHMMSS_mmm\Panorama_YYYYMMDD_HHMMSS_mmm.<ext>
; (timestamped, so repeated panoramas never overwrite each other).
; ImageType: PNG, JPG, TIF or BMP. JpgQuality: 0-1 or 0-100. CameraFOV 0 = game FOV.
; MinimumOverlap is a percentage. Projection: 0 equirectangular, 1 cylindrical,
; 2 rectilinear. HUD and menus are always hidden during the capture.
; FreezeSimulation (M1): attempt to freeze the world simulation (NPCs, physics)
; during the capture via the engine's frozen-time free camera. The run writes
; Diagnostics\\FreezeDiag.json with the observed outcome (never assumed).
; MainQuest always passes True. EdgeFill (M2.2) is DEPRECATED: content-aware
; fill was removed; the native side accepts and ignores the argument.
String Function TakePanorama(String BasePath, String ImageType = "png", Float JpgQuality = 0.95, Float HorizontalCoverage = 180.0, Float VerticalCoverage = 90.0, Float CameraFOV = 0.0, Float MinimumOverlap = 30.0, Int Projection = 0, Int OutputWidth = 8192, Bool KeepSourceImages = False, Bool EdgeFill = False, Bool FreezeSimulation = True) Global Native

Float  Function GetPanoramaProgress() Global Native        ; 0.0 - 1.0
String Function GetPanoramaStatus() Global Native          ; "<State>: <detail>"
Int    Function GetPanoramaImageCount() Global Native      ; planned source frames
Int    Function GetPanoramaCapturedCount() Global Native   ; frames acquired so far
Bool   Function IsPanoramaBusy() Global Native
Function CancelPanorama() Global Native

