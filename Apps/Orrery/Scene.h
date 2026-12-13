#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Protocol/GraphicsOutput.h>

typedef struct {
  int view, speed, fps;
  BOOLEAN pause, hud, paths;
  double time;
} Controls;

BOOLEAN InitScene(int width, int height);
void FreeScene(void);
EFI_STATUS Render(EFI_GRAPHICS_OUTPUT_PROTOCOL *g, Controls state, BOOLEAN reset);
