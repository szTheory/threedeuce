/* Core-only real-time factor: guest seconds per CPU second, observers off.
   The guest is the authored play fixture, so the figure is a floor for the
   core's own overhead, not game performance. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "../src/machine.h"

#define FIELD_TICKS UINT64_C(208542)
#define FIELDS 600

static void count_frame(void *context, uint64_t tick, const uint32_t *pixels,
                        uint32_t width, uint32_t height, size_t stride) {
  (void)tick;
  (void)pixels;
  (void)width;
  (void)height;
  (void)stride;
  ++*(unsigned long *)context;
}

int main(int argc, char **argv) {
  static uint8_t image[MACHINE_ROM_SIZE];
  unsigned long frames = 0;
  machine_sinks sinks = {count_frame, NULL, &frames};
  machine *instance = NULL;
  machine_stop stop;
  FILE *file;
  clock_t start;
  double cpu_seconds;
  size_t length;
  int field;

  if (argc != 2 || (file = fopen(argv[1], "rb")) == NULL) {
    return EXIT_FAILURE;
  }
  length = fread(image, 1, sizeof(image), file);
  if (fclose(file) != 0 || length != sizeof(image) ||
      machine_create(&instance) != MACHINE_STATUS_OK ||
      machine_load_firmware(instance, image, sizeof(image)) !=
          MACHINE_STATUS_OK) {
    return EXIT_FAILURE;
  }
  start = clock();
  for (field = 0; field < FIELDS; ++field) {
    /* A guest that stopped must not be timed. */
    if (machine_advance_observed(instance, FIELD_TICKS, NULL, NULL, &sinks,
                                 &stop) != MACHINE_STATUS_BUDGET) {
      (void)puts("rtf: guest stopped");
      return EXIT_FAILURE;
    }
  }
  cpu_seconds = (double)(clock() - start) / (double)CLOCKS_PER_SEC;
  machine_destroy(instance);
  if (cpu_seconds <= 0.0 || frames == 0) {
    return EXIT_FAILURE;
  }
  (void)printf("rtf=%.1f fields=%d frames=%lu cpu-seconds=%.3f\n",
               (double)FIELDS * 1001.0 / 60000.0 / cpu_seconds, FIELDS, frames,
               cpu_seconds);
  return EXIT_SUCCESS;
}
