#include "Scene.h"
#include <Library/BaseLib.h>
#include <Library/UefiBootServicesTableLib.h>

__attribute__((used)) int _fltused = 0;

// Prefer 720p. Limit software rendering on very large or portrait displays.
static void SelectMode(EFI_GRAPHICS_OUTPUT_PROTOCOL *g) {
  UINT32 best = g->Mode->Mode, score = MAX_UINT32;
  for (UINT32 i = 0; i < g->Mode->MaxMode; ++i) {
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info;
    UINTN size;
    if (EFI_ERROR(g->QueryMode(g, i, &size, &info))) continue;
    int w = info->HorizontalResolution, h = info->VerticalResolution;
    FreePool(info);
    if (w < 640 || h < 480 || w > 2560 || h > 1600) continue;
    UINT32 s = ABS(w-1280) + ABS(h-720)*2;
    if (s < score) { best = i; score = s; }
  }
  if (best != g->Mode->Mode) g->SetMode(g, best);
}

EFI_STATUS EFIAPI UefiMain(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
  EFI_GRAPHICS_OUTPUT_PROTOCOL *g;
  EFI_STATUS result = gBS->LocateProtocol(&gEfiGraphicsOutputProtocolGuid, NULL, (void **)&g);
  if (EFI_ERROR(result)) return result;
  UINT32 original = g->Mode->Mode;
  BOOLEAN cursor = st->ConOut->Mode->CursorVisible;
  st->ConOut->EnableCursor(st->ConOut, FALSE);
  SelectMode(g);
  int w = g->Mode->Info->HorizontalResolution, h = g->Mode->Info->VerticalResolution;
  if (w < 640 || h < 480 || w > 4096 || h > 2400) {
    result = EFI_UNSUPPORTED;
    goto done;
  }
  // Calibrate the x64 timestamp counter once. Stall only for the remaining frame budget.
  UINT64 start = AsmReadTsc();
  gBS->Stall(100000);
  INT64 hz = (INT64)(AsmReadTsc() - start) * 10;
  if (hz <= 0) { result = EFI_DEVICE_ERROR; goto done; }
  if (!InitScene(w, h)) { result = EFI_OUT_OF_RESOURCES; goto done; }
  gBS->SetWatchdogTimer(0, 0, 0, NULL);
  Controls c = {0, 1, 0, FALSE, TRUE, TRUE, 0};
  BOOLEAN reset = TRUE;
  UINT64 last = AsmReadTsc(), sample = last;
  int frames = 0;
  for (;;) {
    UINT64 now = AsmReadTsc();
    if (!c.pause) c.time += (double)(INT64)(now-last) * c.speed / hz;
    last = now;
    EFI_INPUT_KEY k;
    while (!EFI_ERROR(st->ConIn->ReadKeyStroke(st->ConIn, &k))) {
      int ch = k.UnicodeChar;
      if (ch >= 'A' && ch <= 'Z') ch += 32;
      if (k.ScanCode == SCAN_ESC || ch == 27 || ch == 'q') goto done;
      if (ch == ' ') c.pause = !c.pause;
      if (ch == 'h') c.hud = !c.hud;
      if (ch == 'o') c.paths = !c.paths;
      if (ch == 'r') { c.time = 0; c.speed = 1; c.view = 0; }
      if (ch >= '0' && ch <= '4') c.view = ch-'0';
      if (ch == 9 || k.ScanCode == SCAN_RIGHT) c.view = (c.view+1)%5;
      if (k.ScanCode == SCAN_LEFT) c.view = (c.view+4)%5;
      if ((ch == '=' || ch == '+' || k.ScanCode == SCAN_UP) && c.speed < 16) c.speed *= 2;
      if ((ch == '-' || k.ScanCode == SCAN_DOWN) && c.speed > 1) c.speed /= 2;
      reset = TRUE;
      frames = 0;
      sample = now;
      c.fps = 0;
    }
    if ((INT64)(now-sample) >= hz) {
      c.fps = (int)((frames*hz + (INT64)(now-sample)/2)/(INT64)(now-sample));
      frames = 0;
      sample = now;
    }
    if (!c.pause || reset) {
      result = Render(g, c, reset);
      if (EFI_ERROR(result)) break;
      ++frames;
      reset = FALSE;
    }
    INT64 remaining = hz/60 - (INT64)(AsmReadTsc()-now);
    if (remaining > 0) gBS->Stall((UINTN)(remaining*1000000/hz));
  }
done:
  FreeScene();
  if (g->Mode->Mode != original) g->SetMode(g, original);
  st->ConOut->ClearScreen(st->ConOut);
  st->ConOut->EnableCursor(st->ConOut, cursor);
  return result;
}
