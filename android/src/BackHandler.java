// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright The XCSoar Project

package org.xcsoar;

import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

/**
 * With targetSdkVersion 36, Android 16 (API 36) does not send
 * KEYCODE_BACK to the #Activity anymore; instead, an
 * #OnBackInvokedCallback must be registered.  This class forwards
 * those calls to XCSoar.onBack().
 *
 * This is a separate class because #OnBackInvokedCallback does not
 * exist prior to API 33; it must not be loaded on older versions.
 */
final class BackHandler implements OnBackInvokedCallback {
  private final XCSoar activity;

  private BackHandler(XCSoar activity) {
    this.activity = activity;
  }

  static void register(XCSoar activity) {
    activity.getOnBackInvokedDispatcher()
      .registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                                     new BackHandler(activity));
  }

  @Override
  public void onBackInvoked() {
    activity.onBack();
  }
}
