/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
// Air Strike 3D demo - S60 3rd Edition FP2 frontend (Nokia E72, 320x240 landscape)
// Renders the portable engine into an EColor64K (RGB565) bitmap and blits it each frame.
// Game logic runs at the original fixed 100 Hz tick; rendering as fast as the CPU allows.

#include <eikstart.h>
#include <aknapp.h>
#include <akndoc.h>
#include <aknappui.h>
#include <coecntrl.h>
#include <fbs.h>
#include <e32keys.h>
#include <hal.h>
#include <f32file.h>
#include <e32std.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mdaaudiooutputstream.h>
#include <w32std.h>
#include <hal_data.h>
#include <mda/common/audio.h>

extern "C" {
#include "aw.h"
#include "vm.h"
#include "snd.h"
}

// ---- crash diagnostics: native file + exception handler ----
static RFs gFs; static RFile gLog; static TBool gLogOpen;
static void LogLine(const char *txt)
{
    if (!gLogOpen) return;
    TPtrC8 p((const TUint8 *)txt, strlen(txt));
    gLog.Write(p); gLog.Write(_L8("\r\n")); gLog.Flush();
}
static void ExcHandler(TExcType aType)
{
    char buf[256];
    sprintf(buf, "*** EXCEPTION type=%d stage=%d ent=%d def=%s script=%s pc=%d event=%d", (int)aType, g_trace.stage, g_trace.ent,
            g_trace.def ? g_trace.def : "-", g_trace.script ? g_trace.script : "-", g_trace.pc, g_trace.event);
    LogLine(buf);
    User::Panic(_L("ASCRASH"), g_trace.stage * 1000 + (int)aType);
}
static void OpenLog(const TDesC &aPath)
{
    if (gFs.Connect() != KErrNone) return;
    TInt r = gLog.Open(gFs, aPath, EFileWrite | EFileShareAny);
    if (r == KErrNotFound) r = gLog.Create(gFs, aPath, EFileWrite | EFileShareAny);
    if (r == KErrNone) { TInt pos = 0; gLog.Seek(ESeekEnd, pos); gLogOpen = ETrue; }
}

const TUid KUidAirStrike = { 0xE0A7B002 };

extern "C" double hb_now(void)
{
    static TInt freq = 0;
    if (!freq) HAL::Get(HALData::EFastCounterFrequency, freq);
    return (double)(TUint32)User::FastCounter() / (double)freq;
}
extern "C" double g_prof[8];
static u16 s_fb[SCR_W * SCR_H];

extern "C" void *hb_readfile(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *d = malloc(n);
    if (!d || fread(d, 1, n, f) != (size_t)n) { fclose(f); free(d); return 0; }
    fclose(f); *size = n; return d;
}

// ---------------------------------------------------------------------------
// Sound: one PCM stream (22050 Hz stereo s16) fed by the engine mixer (sfx + ADPCM music).
// Callbacks run in this thread's active scheduler between game frames, so no locking is needed.
class CAsAudio : public CBase, public MMdaAudioOutputStreamCallback
{
public:
    enum { KBufs = 3, KFrames = 1024 };
    static CAsAudio *NewL() { CAsAudio *a = new (ELeave) CAsAudio; return a; }
    ~CAsAudio() { Stop(); delete iStream; }
    void Start()
    {
        if (iState != EIdle) return;
        if (!iStream) {
            TRAPD(err, iStream = CMdaAudioOutputStream::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTime));
            if (err) { LogErr("audio NewL", err); return; }
        }
        iSettings.Query();
        iSettings.iSampleRate = TMdaAudioDataSettings::ESampleRate22050Hz;
        iSettings.iChannels = TMdaAudioDataSettings::EChannelsStereo;
        iSettings.iFlags = TMdaAudioDataSettings::ENoNetworkRouting;
        iState = EOpening;
        iStream->Open(&iSettings);
    }
    void Stop() { if (iStream && iState != EIdle) { iState = EStopping; iStream->Stop(); } }
    /* called every game frame: reopen after an underflow / interruption (another app took the audio) */
    void Poll() { if (iState == EIdle && iRetry > 0 && --iRetry == 0) Start(); }
    void Resume() { iRetry = 1; Poll(); }
    // MMdaAudioOutputStreamCallback
    void MaoscOpenComplete(TInt aError)
    {
        if (aError) { LogErr("audio open", aError); iState = EIdle; iRetry = 200; return; }
        TRAPD(err, iStream->SetAudioPropertiesL(TMdaAudioDataSettings::ESampleRate22050Hz, TMdaAudioDataSettings::EChannelsStereo));
        if (err) { LogErr("audio props", err); }
        iStream->SetVolume(iStream->MaxVolume() * 3 / 4);
        iState = EPlaying;
        for (TInt i = 0; i < KBufs; i++) Feed(i);
    }
    void MaoscBufferCopied(TInt aError, const TDesC8 &aBuffer)
    {
        if (aError || iState != EPlaying) return;
        for (TInt i = 0; i < KBufs; i++) if (aBuffer.Ptr() == (const TUint8 *)iBuf[i]) { Feed(i); return; }
    }
    void MaoscPlayComplete(TInt aError)
    {
        if (iState == EPlaying) { LogErr("audio stopped", aError); iRetry = 30; }   // underflow/preempted: reopen soon
        iState = EIdle;
    }
private:
    void Feed(TInt i)
    {
        snd_mix(iBuf[i], KFrames);
        iDes[i].Set((const TUint8 *)iBuf[i], KFrames * 4);
        TRAPD(err, iStream->WriteL(iDes[i]));
        if (err) LogErr("audio write", err);
    }
    static void LogErr(const char *what, TInt err) { char b[64]; sprintf(b, "%s: %d", what, (int)err); LogLine(b); }
    enum { EIdle, EOpening, EPlaying, EStopping };
    CMdaAudioOutputStream *iStream;
    TMdaAudioDataSettings iSettings;
    TInt16 iBuf[KBufs][KFrames * 2];
    TPtrC8 iDes[KBufs];
    TInt iState, iRetry;
};

// ---------------------------------------------------------------------------
class CAsView : public CCoeControl, public MDirectScreenAccess
{
public:
    static CAsView *NewL(const TRect &aRect)
    {
        CAsView *self = new (ELeave) CAsView;
        CleanupStack::PushL(self); self->ConstructL(aRect); CleanupStack::Pop(self);
        return self;
    }
    ~CAsView()
    {
        if (iTimer) iTimer->Cancel();
        if (iDsa) { iDsa->Cancel(); delete iDsa; }
        delete iAudio;
        delete iTimer; delete iBitmap;
    }
    TKeyResponse OfferKeyEventL(const TKeyEvent &aKey, TEventCode aType)
    {
        TInt bit = 0;
        switch (aKey.iScanCode) {
        case EStdKeyUpArrow:    bit = KEY_UP; break;
        case EStdKeyDownArrow:  bit = KEY_DOWN; break;
        case EStdKeyLeftArrow:  bit = KEY_LEFT; break;
        case EStdKeyRightArrow: bit = KEY_RIGHT; break;
        case EStdKeyDevice3:    bit = KEY_FIRE; break;         // navi centre: fire
        case '0': case EStdKeySpace: bit = KEY_MISSILE; break;
        case '1': bit = KEY_AUTOFIRE; break;               // toggle auto fire
        case EStdKeyEnter: bit = KEY_FIRE; break;          // E72 qwerty enter = select/fire
        case EStdKeyDevice0: case EStdKeyDevice1:          // softkeys: pause / back
        case EStdKeyBackspace: bit = KEY_BACK; break;
        default: break;
        }
        if (!bit) return EKeyWasNotConsumed;
        if (aType == EEventKeyDown) iKeys |= bit;
        else if (aType == EEventKeyUp) iKeys &= ~bit;
        return EKeyWasConsumed;
    }
private:
    void ConstructL(const TRect &aRect)
    {
        CreateWindowL();
        SetRect(aRect);
        iBitmap = new (ELeave) CFbsBitmap;
        User::LeaveIfError(iBitmap->Create(TSize(SCR_W, SCR_H), EColor64K));
        strcpy(iLogPath, "c:\\data\\airstrike\\log.txt");
        TInt r = game_init("c:\\data\\airstrike");
        if (r) { r = game_init("e:\\data\\airstrike"); strcpy(iLogPath, "e:\\data\\airstrike\\log.txt"); }
        OpenLog(iLogPath[0] == 'e' ? _L("e:\\data\\airstrike\\log.txt") : _L("c:\\data\\airstrike\\log.txt"));
        { char b[64]; sprintf(b, "--- start v10, init=%d", (int)r); LogLine(b); }
        User::SetExceptionHandler(ExcHandler, KExceptionFault | KExceptionInteger | KExceptionFpe | KExceptionAbort);
        iFpsStart = User::NTickCount();
        iInitError = r;
        HAL::Get(HALData::ENanoTickPeriod, iTickPeriodUs);
        iLastTick = User::NTickCount();
        if (!r) { TRAPD(aerr, iAudio = CAsAudio::NewL()); if (iAudio) iAudio->Start(); }
        iTimer = CPeriodic::NewL(CActive::EPriorityIdle);   // lowest: system/view-server events always run first (fixes ViewSrv 11)
        iTimer->Start(1000, 1000, TCallBack(Tick, this));   // as fast as the CPU allows
        ActivateL();
        InitDsa();
    }
    /* ---- Direct Screen Access: write the frame straight into display memory (skips the window server's
       per-frame 16->32 bit conversion and copy). Falls back to BitBlt whenever it is not usable. */
    void InitDsa()
    {
        TInt mode = 0, addr = 0, bpp = 0, stride = 0, first = 0, w = 0, h = 0;
        HAL::Get(HALData::EDisplayMode, mode);
        bpp = mode; HAL::Get(HALData::EDisplayBitsPerPixel, bpp);
        stride = mode; HAL::Get(HALData::EDisplayOffsetBetweenLines, stride);
        first = mode; HAL::Get(HALData::EDisplayOffsetToFirstPixel, first);
        HAL::Get(HALData::EDisplayMemoryAddress, addr);
        HAL::Get(HALData::EDisplayXPixels, w); HAL::Get(HALData::EDisplayYPixels, h);
        { char b[128]; sprintf(b, "dsa: mode %d bpp %d stride %d first %d addr %x %dx%d", (int)mode, (int)bpp, (int)stride, (int)first, (unsigned)addr, (int)w, (int)h); LogLine(b); }
        TRAPD(err, iDsa = CDirectScreenAccess::NewL(iCoeEnv->WsSession(), *iCoeEnv->ScreenDevice(), Window(), *this));
        if (err) { LogLine("dsa: NewL failed"); iDsa = 0; return; }
        StartDsa();
    }
    void StartDsa()
    {
        if (!iDsa) return;
        TRAPD(err, iDsa->StartL());
        iDsaOn = err == KErrNone;
        if (!iDsaOn) { char b[48]; sprintf(b, "dsa: StartL %d", (int)err); LogLine(b); }
    }
    void AbortNow(RDirectScreenAccess::TTerminationReasons) { iDsaOn = EFalse; }    // something covers the window
    void Restart(RDirectScreenAccess::TTerminationReasons) { StartDsa(); }
    /* blit through DSA if the whole game area is ours; returns EFalse to use DrawNow() instead */
    TBool DsaBlit()
    {   /* blit with the DSA graphics context (drawn in our process, straight to the screen device);
           the raw HAL display address is not the visible screen on the E72 (stride 8192), so it is not used */
        if (!iDsaOn) return EFalse;
        TRect r = Rect(); TPoint o = PositionRelativeToScreen();
        TPoint at(o.iX + (r.Width() - SCR_W) / 2, o.iY + (r.Height() - SCR_H) / 2);
        RRegion *reg = iDsa->DrawingRegion();
        if (!reg || reg->Count() != 1 || !reg->RectangleList()[0].Contains(at) ||
            !reg->RectangleList()[0].Contains(at + TPoint(SCR_W - 1, SCR_H - 1))) return EFalse;
        iDsa->Gc()->BitBlt(at, iBitmap);
        iDsa->ScreenDevice()->Update();
        return ETrue;
    }
public:
    /* app sent to background (call, menu key): pause the game and stop burning CPU */
    void SetForeground(TBool aFg)
    {
        if (!iTimer) return;
        if (!aFg) { game_pause(); iKeys = 0; if (iTimer->IsActive()) iTimer->Cancel(); if (iAudio) iAudio->Stop(); }
        else {
            if (!iTimer->IsActive()) { iLastTick = User::NTickCount(); iTimer->Start(1000, 1000, TCallBack(Tick, this)); }
            if (iAudio) iAudio->Resume();
        }
    }
private:
    static TInt Tick(TAny *aSelf) { ((CAsView *)aSelf)->DoFrame(); return 1; }
    void DoFrame()
    {
        if (iInitError) { DrawNow(); return; }
        TUint now = User::NTickCount();
        iAccUs += (TInt)(now - iLastTick) * iTickPeriodUs;
        iLastTick = now;
        if (iAccUs > 50000) iAccUs = 50000;
        game_step(iKeys, iAccUs / 1000000.0f);                    // scripts use frametime like the original
        if (iAudio) iAudio->Poll();
        iAccUs = 0;
        if (g_want_exit) {                                        // EXIT chosen in the main menu
            iTimer->Cancel();
            CEikonEnv::Static()->EikAppUi()->HandleCommandL(EEikCmdExit);
            return;
        }
        game_render(s_fb, SCR_W);                                 // own (surely cached) buffer, copied to the bitmap below
        {   // fps counter + heartbeat log (diagnostics for device testing)
            iFrames++; iTotalFrames++;
            iFpsUs += (TInt)(User::NTickCount() - iFpsStart) * iTickPeriodUs;
            iFpsStart = User::NTickCount();
            if (iFpsUs >= 1000000) { iFps = iFrames * 1000000 / iFpsUs; iFrames = 0; iFpsUs = 0; iLogSec++; }
            char buf[64];
            sprintf(buf, "%d FPS", iFps);
            if (g_showfps) r_text(SCR_W / 2 - 18, 4, buf, 0x07e0);
            if (iLogSec >= 1) {
                iLogSec = 0;
                char dbg[400], line[512]; TInt big = 0;
                game_debug(dbg);
                {   /* per-stage ms per frame since last line: update, clear, world, ents, blit */
                    static int lastframes; int nf = iTotalFrames - lastframes; lastframes = iTotalFrames;
                    if (nf < 1) nf = 1;
                    sprintf(line, "t=%u fps=%d ms[upd %.1f clr %.1f world %.1f ents %.1f cpy %.1f blit %.1f] heapfree=%d %s", User::NTickCount() * iTickPeriodUs / 1000, iFps,
                            g_prof[0] * 1000 / nf, g_prof[1] * 1000 / nf, g_prof[2] * 1000 / nf, g_prof[3] * 1000 / nf, g_prof[5] * 1000 / nf, g_prof[4] * 1000 / nf, (int)User::Available(big), dbg);
                    for (int k = 0; k < 8; k++) g_prof[k] = 0;
                }
                LogLine(line);
            }
        }
        {
            double t0 = hb_now();
            iBitmap->LockHeap();
            {
                u16 *bd = (u16 *)iBitmap->DataAddress(); int pitch = CFbsBitmap::ScanLineLength(SCR_W, EColor64K) / 2;
                if (pitch == SCR_W) memcpy(bd, s_fb, sizeof(s_fb));
                else for (int yy = 0; yy < SCR_H; yy++) memcpy(bd + yy * pitch, s_fb + yy * SCR_W, SCR_W * 2);
            }
            iBitmap->UnlockHeap();
            g_prof[5] += hb_now() - t0;
        }
        { double t0 = hb_now(); if (!DsaBlit()) DrawNow(); g_prof[4] += hb_now() - t0; }
        User::ResetInactivityTime();                              // keep backlight on
    }
    void Draw(const TRect &) const
    {
        CWindowGc &gc = SystemGc();
        if (iInitError) {
            gc.SetBrushColor(KRgbBlack); gc.Clear();
            return;
        }
        TRect r = Rect();
        TPoint at((r.Width() - SCR_W) / 2, (r.Height() - SCR_H) / 2);
        gc.BitBlt(at, iBitmap);
    }
    CFbsBitmap *iBitmap;
    CPeriodic *iTimer;
    CAsAudio *iAudio;
    CDirectScreenAccess *iDsa; TBool iDsaOn;

    TInt iKeys, iInitError, iTickPeriodUs, iAccUs;
    TInt iFrames, iFpsUs, iFps, iLogSec, iTotalFrames;
    TUint iFpsStart;
    char iLogPath[64];
    TUint iLastTick;
};

// ---------------------------------------------------------------------------
class CAsAppUi : public CAknAppUi
{
public:
    void ConstructL()
    {
        BaseConstructL(EAknEnableSkin);
        SetOrientationL(EAppUiOrientationLandscape);
        iView = CAsView::NewL(ApplicationRect());
        AddToStackL(iView);
    }
    ~CAsAppUi() { if (iView) { RemoveFromStack(iView); delete iView; } }
    void HandleCommandL(TInt aCmd) { if (aCmd == EEikCmdExit || aCmd == EAknSoftkeyExit) Exit(); }
    TKeyResponse HandleKeyEventL(const TKeyEvent &aKey, TEventCode aType)
    {
        if (aType == EEventKey && aKey.iCode == EKeyNo) { Exit(); return EKeyWasConsumed; }   // red key quits
        return EKeyWasNotConsumed;
    }
    void HandleForegroundEventL(TBool aForeground)
    {
        CAknAppUi::HandleForegroundEventL(aForeground);
        if (iView) iView->SetForeground(aForeground);
    }
private:
    CAsView *iView;
};

class CAsDocument : public CAknDocument
{
public:
    CAsDocument(CEikApplication &aApp) : CAknDocument(aApp) {}
    CEikAppUi *CreateAppUiL() { return new (ELeave) CAsAppUi; }
};

class CAsApplication : public CAknApplication
{
    TUid AppDllUid() const { return KUidAirStrike; }
    CApaDocument *CreateDocumentL() { return new (ELeave) CAsDocument(*this); }
};

LOCAL_C CApaApplication *NewApplication() { return new CAsApplication; }
GLDEF_C TInt E32Main() { return EikStart::RunApplication(NewApplication); }
