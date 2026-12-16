#include <libfuturo/libfuturo.h>

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *status_name(lf_status status) {
  switch (status) {
  case LF_OK:
    return "LF_OK";
  case LF_INVALID_ARGUMENT:
    return "LF_INVALID_ARGUMENT";
  case LF_UNSUPPORTED:
    return "LF_UNSUPPORTED";
  case LF_LIMIT_EXCEEDED:
    return "LF_LIMIT_EXCEEDED";
  case LF_BUFFER_TOO_SMALL:
    return "LF_BUFFER_TOO_SMALL";
  case LF_RESOURCE_EXHAUSTED:
    return "LF_RESOURCE_EXHAUSTED";
  }
  return "LF_UNKNOWN_STATUS";
}

static int fail(const char *stage, const char *check, const char *actual) {
  (void)fprintf(stderr, "FAIL stage=%s check=%s actual=%s\n", stage, check,
                actual);
  return 1;
}

#define REQUIRE(condition, stage, check)                                      \
  do {                                                                         \
    if (!(condition)) {                                                        \
      return fail((stage), (check), "mismatch");                             \
    }                                                                          \
  } while (0)

#define REQUIRE_STATUS(actual_status, expected_status, stage, check)          \
  do {                                                                         \
    if ((actual_status) != (expected_status)) {                               \
      return fail((stage), (check), status_name(actual_status));              \
    }                                                                          \
  } while (0)

static int same_bytes(const uint8_t *actual, const uint8_t *expected,
                      size_t count) {
  return memcmp(actual, expected, count) == 0;
}

static int run_probe(int wrong_video, int wrong_audio) {
  static const uint8_t content[4] = {'L', 'F', 'T', '1'};
  static const uint8_t imported_media[4] = {76U, 70U, 0x31U, 0x32U};
  static const uint8_t imported_media_expected[4] = {76U, 70U, 0x31U, 0x32U};
  static const uint8_t initial_media_expected[4] = {76U, 70U, 0U, 0U};
  static const uint8_t first_video_expected[4] = {1U, 1U, 0U, 2U};
  static const uint8_t second_video_expected[4] = {3U, 5U, 1U, 8U};
  static const uint8_t fourth_video_expected[4] = {4U, 7U, 1U, 11U};
  static const int16_t first_audio_expected[2] = {16, -16};
  static const int16_t second_audio_expected[4] = {48, -48, 80, -80};
  static const int16_t fourth_audio_expected[2] = {112, -112};
  static const uint8_t video_sentinel[4] = {0xa5U, 0xa5U, 0xa5U, 0xa5U};
  static const int16_t audio_sentinel[10] = {1234, 1234, 1234, 1234, 1234,
                                              1234, 1234, 1234, 1234, 1234};
  const char *const missing_profile = "threedeuce-fz1-ntsc-v1";
  lf_profile profile = {.struct_size = sizeof(profile)};
  lf_status status = lf_get_profile("synthetic-v1", NULL, &profile);
  lf_instance *instance = NULL;
  lf_load_request load_request = {.struct_size = sizeof(load_request),
                                  .content_data = content,
                                  .content_size_bytes = sizeof(content),
                                  .configuration_id = NULL};
  lf_load_result load_result = {.struct_size = sizeof(load_result)};
  lf_input input = {.struct_size = sizeof(input), .buttons = 0U};
  lf_run_request run_request = {.struct_size = sizeof(run_request)};
  lf_run_result run_result = {.struct_size = sizeof(run_result)};
  lf_media_info media_info = {.struct_size = sizeof(media_info)};
  uint8_t copied_media[4] = {0U, 0U, 0U, 0U};
  uint8_t video[4] = {0U, 0U, 0U, 0U};
  int16_t audio[10] = {0};
  uint32_t supported = 0U;

  REQUIRE_STATUS(status, LF_OK, "profile", "synthetic-query");
  REQUIRE(strcmp(profile.profile_id, "synthetic-v1") == 0, "profile",
          "profile-id");
  REQUIRE(strcmp(profile.core_id, "synthetic") == 0, "profile", "core-id");
  REQUIRE(profile.build_id != NULL && profile.build_id[0] != '\0', "profile",
          "build-id");
  REQUIRE(profile.api_revision == 1U && profile.behavior_revision == 1U,
          "profile", "revisions");
  REQUIRE(profile.input_mask == UINT32_C(3), "profile", "input-mask");
  REQUIRE(profile.max_work_units == 4U && profile.max_guest_units == 8U,
          "profile", "work-limits");
  REQUIRE(profile.atomic_quantum_units == 1U &&
              profile.max_overshoot_units == 0U,
          "profile", "atomicity");
  REQUIRE(profile.time_unit == LF_TIME_SYNTHETIC_STEP &&
              profile.input_sampling == LF_INPUT_AT_ADVANCE_START,
          "profile", "time-and-input-sampling");
  REQUIRE(profile.video_format == LF_VIDEO_GRAY8 &&
              profile.video_width == 2U && profile.video_height == 2U &&
              profile.video_bytes_per_pixel == 1U &&
              profile.min_video_stride_bytes == 2U,
          "profile", "video-shape");
  REQUIRE(profile.audio_encoding == LF_AUDIO_S16_NATIVE &&
              profile.audio_layout == LF_AUDIO_INTERLEAVED &&
              profile.audio_rate_numerator == 8000U &&
              profile.audio_rate_denominator == 1U &&
              profile.audio_channels == 1U &&
              profile.max_audio_samples_per_call == 8U,
          "profile", "audio-shape");
  REQUIRE(profile.media_extent_bytes == 4U && profile.max_content_bytes == 0U,
          "profile", "media-and-content-limits");
  REQUIRE(profile.effective_configuration_id != NULL &&
              strcmp(profile.effective_configuration_id,
                     "synthetic-default") == 0,
          "profile", "effective-configuration");
  REQUIRE(profile.frame_rate_numerator == 0U &&
              profile.frame_rate_denominator == 0U,
          "profile", "undeclared-frame-rate");

  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_LOGICAL_INPUT,
                             &supported);
  REQUIRE_STATUS(status, LF_OK, "capability", "input-status");
  REQUIRE(supported == 1U, "capability", "input-supported");
  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_BOUNDED_EXECUTION,
                             &supported);
  REQUIRE_STATUS(status, LF_OK, "capability", "bounded-status");
  REQUIRE(supported == 1U, "capability", "bounded-supported");
  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_SOFTWARE_VIDEO,
                             &supported);
  REQUIRE_STATUS(status, LF_OK, "capability", "video-status");
  REQUIRE(supported == 1U, "capability", "video-supported");
  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_AUDIO, &supported);
  REQUIRE_STATUS(status, LF_OK, "capability", "audio-status");
  REQUIRE(supported == 1U, "capability", "audio-supported");
  status = lf_get_capability("synthetic-v1", NULL,
                             LF_CAP_IN_MEMORY_MEDIA_COPY, &supported);
  REQUIRE_STATUS(status, LF_OK, "capability", "media-status");
  REQUIRE(supported == 1U, "capability", "media-supported");
  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_SNAPSHOT,
                             &supported);
  REQUIRE_STATUS(status, LF_UNSUPPORTED, "capability", "snapshot-status");
  REQUIRE(supported == 0U, "capability", "snapshot-unsupported");
  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_HARDWARE_VIDEO,
                             &supported);
  REQUIRE_STATUS(status, LF_UNSUPPORTED, "capability",
                 "hardware-video-status");
  REQUIRE(supported == 0U, "capability", "hardware-video-unsupported");
  status = lf_get_capability("synthetic-v1", NULL, LF_CAP_CONCURRENT_USE,
                             &supported);
  REQUIRE_STATUS(status, LF_UNSUPPORTED, "capability", "concurrency-status");
  REQUIRE(supported == 0U, "capability", "concurrency-unsupported");

  status = lf_get_profile(missing_profile, NULL, &profile);
  REQUIRE_STATUS(status, LF_INVALID_ARGUMENT, "profile",
                 "opera-profile-absent");
  supported = 1U;
  status = lf_get_capability(missing_profile, NULL, LF_CAP_LOGICAL_INPUT,
                             &supported);
  REQUIRE_STATUS(status, LF_INVALID_ARGUMENT, "capability",
                 "opera-profile-absent");
  REQUIRE(supported == 0U, "capability", "unknown-profile-clears-output");

  status = lf_create("synthetic-v1", NULL, &instance);
  REQUIRE_STATUS(status, LF_OK, "create", "synthetic-instance");
  REQUIRE(instance != NULL, "create", "owning-handle");
  status = lf_load(instance, &load_request, &load_result);
  REQUIRE_STATUS(status, LF_OK, "load", "synthetic-signature");
  REQUIRE(load_result.loaded == 1U &&
              load_result.content_size_bytes == sizeof(content) &&
              load_result.effective_configuration_id != NULL &&
              strcmp(load_result.effective_configuration_id,
                     "synthetic-default") == 0,
          "load", "loaded-result");

  status = lf_copy_media(instance, copied_media, sizeof(copied_media),
                         &media_info);
  REQUIRE_STATUS(status, LF_OK, "media", "initial-copy");
  REQUIRE(same_bytes(copied_media, initial_media_expected,
                     sizeof(initial_media_expected)),
          "media", "initial-bytes");
  REQUIRE(media_info.identity != NULL &&
              strcmp(media_info.identity, "synthetic-media-v1") == 0 &&
              media_info.extent_bytes == 4U &&
              media_info.guest_generation == 0U,
          "media", "initial-metadata");
  status = lf_import_media(instance, "synthetic-media-v1", imported_media,
                           sizeof(imported_media));
  REQUIRE_STATUS(status, LF_OK, "media", "pre-advance-import");
  memset(copied_media, 0, sizeof(copied_media));
  status = lf_copy_media(instance, copied_media, sizeof(copied_media),
                         &media_info);
  REQUIRE_STATUS(status, LF_OK, "media", "copy-imported-media");
  REQUIRE(same_bytes(copied_media, imported_media_expected,
                     sizeof(imported_media_expected)),
          "media", "imported-bytes");
  REQUIRE(media_info.guest_generation == 0U, "media", "import-not-guest-write");

  input.buttons = UINT32_C(1);
  status = lf_set_input(instance, &input);
  REQUIRE_STATUS(status, LF_OK, "advance-zero", "set-pending-input");
  run_request = (lf_run_request){.struct_size = sizeof(run_request),
                                 .work_units = 0U,
                                 .video_data = NULL,
                                 .video_capacity_bytes = 0U,
                                 .video_stride_bytes = 0U,
                                 .audio_data = NULL,
                                 .audio_capacity_samples = 0U};
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_OK, "advance-zero", "zero-work-status");
  REQUIRE(run_result.requested_units == 0U && run_result.actual_units == 0U &&
              run_result.cumulative_units == 0U &&
              run_result.sampled_buttons == 0U &&
              run_result.video_valid == 0U && run_result.audio_valid == 0U &&
              run_result.video_extent_bytes == 0U &&
              run_result.audio_produced_samples == 0U,
          "advance-zero", "zero-work-metadata");

  input.buttons = UINT32_C(0);
  status = lf_set_input(instance, &input);
  REQUIRE_STATUS(status, LF_OK, "input", "restore-idle-input");
  (void)memcpy(video, video_sentinel, sizeof(video));
  (void)memcpy(audio, audio_sentinel, sizeof(audio));
  run_request = (lf_run_request){.struct_size = sizeof(run_request),
                                 .work_units = 1U,
                                 .video_data = video,
                                 .video_capacity_bytes = 3U,
                                 .video_stride_bytes = 2U,
                                 .audio_data = audio,
                                 .audio_capacity_samples = 2U};
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_BUFFER_TOO_SMALL, "reject-video-capacity",
                 "short-video-status");
  REQUIRE(same_bytes(video, video_sentinel, sizeof(video)) &&
              memcmp(audio, audio_sentinel, 2U * sizeof(audio[0])) == 0 &&
              run_result.actual_units == 0U &&
              run_result.cumulative_units == 0U,
          "reject-video-capacity", "no-write-or-progress");

  run_request.video_capacity_bytes = sizeof(video);
  run_request.audio_capacity_samples = 1U;
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_BUFFER_TOO_SMALL, "reject-audio-capacity",
                 "short-audio-status");
  REQUIRE(same_bytes(video, video_sentinel, sizeof(video)) &&
              memcmp(audio, audio_sentinel, 2U * sizeof(audio[0])) == 0 &&
              run_result.actual_units == 0U &&
              run_result.cumulative_units == 0U,
          "reject-audio-capacity", "no-write-or-progress");

  run_request.work_units = 1U;
  run_request.audio_capacity_samples = 2U;
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_OK, "advance-one", "positive-work-status");
  if (video[0] != (wrong_video != 0 ? 2U : first_video_expected[0])) {
    return fail("advance-one", "video-byte-0", "expected-value-mismatch");
  }
  REQUIRE(memcmp(video + 1U, first_video_expected + 1U, 3U) == 0,
          "advance-one", "video-bytes-1-to-3");
  if (audio[0] != (wrong_audio != 0 ? 17 : first_audio_expected[0])) {
    return fail("advance-one", "audio-sample-0", "expected-value-mismatch");
  }
  REQUIRE(audio[1] == first_audio_expected[1], "advance-one", "audio-sample-1");
  REQUIRE(run_result.requested_units == 1U && run_result.actual_units == 1U &&
              run_result.overshoot_units == 0U &&
              run_result.sampled_buttons == 0U &&
              run_result.cumulative_units == 1U &&
              run_result.stop_reason == LF_STOP_BUDGET_REACHED &&
              run_result.video_valid == 1U && run_result.audio_valid == 1U &&
              run_result.video_width == 2U && run_result.video_height == 2U &&
              run_result.video_stride_bytes == 2U &&
              run_result.video_extent_bytes == 4U &&
              run_result.audio_produced_samples == 2U &&
              run_result.audio_rate_numerator == 8000U &&
              run_result.audio_rate_denominator == 1U &&
              run_result.audio_channels == 1U,
          "advance-one", "positive-work-metadata");

  status = lf_copy_media(instance, copied_media, sizeof(copied_media),
                         &media_info);
  REQUIRE_STATUS(status, LF_OK, "media", "post-advance-copy");
  REQUIRE(copied_media[0] == 76U && copied_media[1] == 70U &&
              copied_media[2] == 1U && copied_media[3] == 1U &&
              media_info.guest_generation == 1U,
          "media", "post-advance-state");
  status = lf_import_media(instance, "synthetic-media-v1", imported_media,
                           sizeof(imported_media));
  REQUIRE_STATUS(status, LF_INVALID_ARGUMENT, "media",
                 "import-cutoff-after-positive-work");

  input.buttons = UINT32_C(1);
  status = lf_set_input(instance, &input);
  REQUIRE_STATUS(status, LF_OK, "input", "set-a-again");
  run_request.work_units = 2U;
  run_request.audio_capacity_samples = 4U;
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_OK, "advance-two", "positive-work-status");
  REQUIRE(same_bytes(video, second_video_expected, sizeof(video)),
          "advance-two", "video-bytes");
  REQUIRE(memcmp(audio, second_audio_expected, sizeof(second_audio_expected)) == 0,
          "advance-two", "audio-samples");
  REQUIRE(run_result.requested_units == 2U && run_result.actual_units == 2U &&
              run_result.overshoot_units == 0U &&
              run_result.sampled_buttons == 1U &&
              run_result.cumulative_units == 3U &&
              run_result.video_extent_bytes == 4U &&
              run_result.audio_produced_samples == 4U,
          "advance-two", "positive-work-metadata");

  input.buttons = UINT32_C(1);
  status = lf_set_input(instance, &input);
  REQUIRE_STATUS(status, LF_OK, "input", "set-a-before-rejected-work");
  run_request.work_units = 5U;
  run_request.video_capacity_bytes = sizeof(video);
  run_request.audio_capacity_samples = 10U;
  (void)memcpy(video, video_sentinel, sizeof(video));
  (void)memcpy(audio, audio_sentinel, sizeof(audio));
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_LIMIT_EXCEEDED, "reject-work-capacity",
                 "over-call-limit-status");
  REQUIRE(same_bytes(video, video_sentinel, sizeof(video)) &&
              memcmp(audio, audio_sentinel, 10U * sizeof(audio[0])) == 0 &&
              run_result.actual_units == 0U &&
              run_result.cumulative_units == 3U,
          "reject-work-capacity", "no-write-or-progress");

  run_request.work_units = 1U;
  run_request.audio_capacity_samples = 2U;
  run_result.struct_size = sizeof(run_result);
  status = lf_advance(instance, &run_request, &run_result);
  REQUIRE_STATUS(status, LF_OK, "advance-four", "pending-input-after-reject");
  REQUIRE(same_bytes(video, fourth_video_expected, sizeof(video)),
          "advance-four", "video-bytes");
  REQUIRE(memcmp(audio, fourth_audio_expected, sizeof(fourth_audio_expected)) ==
              0,
          "advance-four", "audio-samples");
  REQUIRE(run_result.sampled_buttons == 1U &&
              run_result.cumulative_units == 4U &&
              run_result.audio_produced_samples == 2U,
          "advance-four", "pending-input-and-progress");

  status = lf_copy_media(instance, copied_media, sizeof(copied_media),
                         &media_info);
  REQUIRE_STATUS(status, LF_OK, "media", "final-copy");
  REQUIRE(copied_media[0] == 76U && copied_media[1] == 70U &&
              copied_media[2] == 4U && copied_media[3] == 7U &&
              media_info.guest_generation == 4U,
          "media", "final-state");

  status = lf_get_profile("synthetic-v1", NULL, &profile);
  REQUIRE_STATUS(status, LF_OK, "profile", "final-synthetic-query");

  (void)printf("PROFILE id=%s core=%s api=%" PRIu32 " behavior=%" PRIu32
               " build=%s\n",
               profile.profile_id, profile.core_id, profile.api_revision,
               profile.behavior_revision, profile.build_id);
  (void)printf("CAPS input=1 bounded=1 video=1 audio=1 media=1 snapshot=0 "
               "hardware_video=0 concurrent=0\n");
  (void)printf("LIMITS input_mask=%" PRIu32 " max_call=%" PRIu32
               " max_lifetime=%" PRIu32 " quantum=%" PRIu32
               " overshoot=%" PRIu32 " time_unit=%d sampling=%d\n",
               profile.input_mask, profile.max_work_units,
               profile.max_guest_units, profile.atomic_quantum_units,
               profile.max_overshoot_units, (int)profile.time_unit,
               (int)profile.input_sampling);
  (void)printf("OUTPUT video=GRAY8-2x2-stride2 pixels=1,1,0,2->3,5,1,8 "
               "audio=S16-mono-8000 samples=16,-16->48,-48,80,-80\n");
  (void)printf("MEDIA identity=synthetic-media-v1 extent=4 preadvance_import=ok "
               "postadvance_import=LF_INVALID_ARGUMENT generation=4\n");
  (void)printf("PROFILE id=%s status=LF_INVALID_ARGUMENT\n", missing_profile);

  status = lf_destroy(&instance);
  REQUIRE_STATUS(status, LF_OK, "destroy", "destroy-status");
  REQUIRE(instance == NULL, "destroy", "owner-cleared");
  status = lf_destroy(&instance);
  REQUIRE_STATUS(status, LF_OK, "destroy", "null-owner-no-op");
  (void)printf("LIFETIME destroyed=1 owner_cleared=1 null_destroy=ok\n");
  return 0;
}

int main(int argc, char **argv) {
  int wrong_video = 0;
  int wrong_audio = 0;
  if (argc == 2 && strcmp(argv[1], "--wrong-expected-byte") == 0) {
    wrong_video = 1;
  } else if (argc == 2 && strcmp(argv[1], "--wrong-expected-sample") == 0) {
    wrong_audio = 1;
  } else if (argc != 1) {
    return fail("arguments", "usage", "unexpected-argument");
  }
  return run_probe(wrong_video, wrong_audio);
}
