// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright The XCSoar Project

#pragma once

#include "PCMPlayer.hpp"
#include "thread/Mutex.hxx"

#include <aaudio/AAudio.h>

#include <thread>

/**
 * PCMPlayer implementation for Android, based on the AAudio API.
 *
 * This is used by the task bearing audio instead of #AndroidPCMPlayer:
 * OpenSL/ES has only one engine per process, which is shared by all
 * callers of slCreateEngine().  The audio vario (#AndroidPCMPlayer)
 * owns and destroys that engine; a second OpenSL/ES user would
 * destroy it from under the vario (and vice versa), leading to
 * use-after-free crashes.  AAudio has no such shared state.
 */
class AAudioPCMPlayer final : public PCMPlayer {
  /**
   * Only accessed by the thread which calls Start()/Stop(), or by
   * #reopen_thread while #reopen_running is set; Stop() joins
   * #reopen_thread before touching it.
   */
  AAudioStream *stream = nullptr;

  /**
   * Protects #active, #reopen_running and #reopen_thread.
   */
  Mutex mutex;

  /**
   * Shall the stream be playing?  Cleared by Stop() to prevent
   * #reopen_thread from opening a new stream.
   */
  bool active = false;

  /**
   * Is #reopen_thread currently running?
   */
  bool reopen_running = false;

  /**
   * Re-opens the stream after it has been disconnected (e.g. audio
   * routing has changed).  This cannot be done from within the AAudio
   * error callback.
   */
  std::thread reopen_thread;

public:
  AAudioPCMPlayer() = default;
  ~AAudioPCMPlayer() noexcept override;

  AAudioPCMPlayer(const AAudioPCMPlayer &) = delete;
  AAudioPCMPlayer &operator=(const AAudioPCMPlayer &) = delete;

  /* virtual methods from class PCMPlayer */
  bool Start(PCMSynthesiser &source) override;
  void Stop() override;

private:
  bool OpenStream() noexcept;
  void CloseStream() noexcept;

  void Reopen() noexcept;

  static aaudio_data_callback_result_t
  DataCallback(AAudioStream *stream, void *user_data,
               void *audio_data, int32_t num_frames) noexcept;

  static void
  ErrorCallback(AAudioStream *stream, void *user_data,
                aaudio_result_t error) noexcept;
};
