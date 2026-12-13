// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright The XCSoar Project

#include "AAudioPCMPlayer.hpp"
#include "PCMSynthesiser.hpp"
#include "LogFile.hpp"
#include "util/ScopeExit.hxx"

#include <cassert>

static constexpr int64_t NANOS_PER_MILLISECOND = 1000000;

AAudioPCMPlayer::~AAudioPCMPlayer() noexcept
{
  Stop();
}

bool
AAudioPCMPlayer::Start(PCMSynthesiser &_source)
{
  if (source == &_source) {
    /* already playing this source (Configure() gets called after
       every settings change); the synthesiser picks up new
       settings by itself */
    const std::lock_guard lock{mutex};
    if (reopen_running || stream != nullptr)
      return true;

    /* a previous re-open has failed; try again */
  }

  Stop();

  source = &_source;
  if (!OpenStream()) {
    source = nullptr;
    return false;
  }

  const std::lock_guard lock{mutex};
  active = true;
  return true;
}

void
AAudioPCMPlayer::Stop()
{
  std::thread thread;

  {
    const std::lock_guard lock{mutex};
    active = false;
    thread = std::move(reopen_thread);
  }

  /* wait for a pending re-open to finish; it will not open a new
     stream because "active" is now false */
  if (thread.joinable())
    thread.join();

  CloseStream();
  source = nullptr;
}

bool
AAudioPCMPlayer::OpenStream() noexcept
{
  assert(stream == nullptr);
  assert(source != nullptr);

  AAudioStreamBuilder *builder;
  aaudio_result_t result = AAudio_createStreamBuilder(&builder);
  if (result != AAUDIO_OK) {
    LogFormat("AAudioPCMPlayer: AAudio_createStreamBuilder() failed: %s",
              AAudio_convertResultToText(result));
    return false;
  }

  AtScopeExit(builder) { AAudioStreamBuilder_delete(builder); };

  AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
  AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
  AAudioStreamBuilder_setPerformanceMode(builder,
                                         AAUDIO_PERFORMANCE_MODE_NONE);
  AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
  AAudioStreamBuilder_setChannelCount(builder, 1);
  AAudioStreamBuilder_setSampleRate(builder, source->GetSampleRate());
  AAudioStreamBuilder_setDataCallback(builder, DataCallback, this);
  AAudioStreamBuilder_setErrorCallback(builder, ErrorCallback, this);

  AAudioStream *s;
  result = AAudioStreamBuilder_openStream(builder, &s);
  if (result != AAUDIO_OK) {
    LogFormat("AAudioPCMPlayer: AAudioStreamBuilder_openStream() failed: %s",
              AAudio_convertResultToText(result));
    return false;
  }

  result = AAudioStream_requestStart(s);
  if (result != AAUDIO_OK) {
    LogFormat("AAudioPCMPlayer: AAudioStream_requestStart() failed: %s",
              AAudio_convertResultToText(result));
    AAudioStream_close(s);
    return false;
  }

  stream = s;
  return true;
}

void
AAudioPCMPlayer::CloseStream() noexcept
{
  if (stream == nullptr)
    return;

  /* errors are ignored here: the stream may have been disconnected
     already */
  if (AAudioStream_requestStop(stream) == AAUDIO_OK) {
    aaudio_stream_state_t next_state;
    AAudioStream_waitForStateChange(stream, AAUDIO_STREAM_STATE_STOPPING,
                                    &next_state,
                                    100 * NANOS_PER_MILLISECOND);
  }

  /* this waits for the callback thread to finish */
  AAudioStream_close(stream);
  stream = nullptr;
}

void
AAudioPCMPlayer::Reopen() noexcept
{
  CloseStream();

  bool should_open;
  {
    const std::lock_guard lock{mutex};
    should_open = active;
  }

  if (should_open && !OpenStream())
    LogFormat("AAudioPCMPlayer: failed to re-open stream");

  const std::lock_guard lock{mutex};
  reopen_running = false;
}

aaudio_data_callback_result_t
AAudioPCMPlayer::DataCallback([[maybe_unused]] AAudioStream *stream,
                              void *user_data,
                              void *audio_data, int32_t num_frames) noexcept
{
  auto &player = *static_cast<AAudioPCMPlayer *>(user_data);
  assert(player.source != nullptr);

  player.source->Synthesise(static_cast<int16_t *>(audio_data), num_frames);
  return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void
AAudioPCMPlayer::ErrorCallback([[maybe_unused]] AAudioStream *stream,
                               void *user_data,
                               aaudio_result_t error) noexcept
{
  auto &player = *static_cast<AAudioPCMPlayer *>(user_data);

  LogFormat("AAudioPCMPlayer: stream error: %s",
            AAudio_convertResultToText(error));

  if (error != AAUDIO_ERROR_DISCONNECTED)
    return;

  /* the stream must not be closed from within this callback; do it
     in a new thread */

  const std::lock_guard lock{player.mutex};
  if (!player.active || player.reopen_running)
    return;

  /* a previous re-open thread has finished already (because
     reopen_running is false), but needs to be joined */
  if (player.reopen_thread.joinable())
    player.reopen_thread.join();

  try {
    player.reopen_thread = std::thread(&AAudioPCMPlayer::Reopen, &player);
    player.reopen_running = true;
  } catch (...) {
    LogFormat("AAudioPCMPlayer: failed to start re-open thread");
  }
}
