// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright The XCSoar Project

package org.xcsoar;

import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.os.Build;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.View;

/**
 * A library of utility functions for class #Window.
 */
class WindowUtil {
  static final int FULL_SCREEN_WINDOW_FLAGS =
    WindowManager.LayoutParams.FLAG_FULLSCREEN|

    /* Workaround for layout problems in Android KitKat with immersive full
       screen mode: Sometimes the content view was not initialized with the
       correct size, which caused graphics artifacts. */
    WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN|
    WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS|
    WindowManager.LayoutParams.FLAG_LAYOUT_INSET_DECOR|
    WindowManager.LayoutParams.FLAG_TRANSLUCENT_NAVIGATION;

  /**
   * Set / Reset the System UI visibility flags for Immersive Full
   * Screen Mode.
   */
  static void enableImmersiveMode(Window window) {
  }

  static void disableImmersiveMode(Window window) {
  }

  static void enterFullScreenMode(Window window) {
  }

  static void leaveFullScreenMode(Window window, int preserveFlags) {
  }

  /**
   * With targetSdkVersion 35 or later, Android 15 (API 35) draws all
   * windows "edge-to-edge", i.e. below the (transparent) system bars
   * and into the display cutout.  This method keeps our content out
   * of these areas and paints them black.
   *
   * Must be called after Window.setContentView().
   */
  static void avoidSystemBars(Window window) {
    if (Build.VERSION.SDK_INT < 35)
      /* older versions do that automatically */
      return;

    final View content = window.findViewById(android.R.id.content);
    content.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
        @Override
        public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
          final Insets i = insets.getInsets(WindowInsets.Type.systemBars() |
                                            WindowInsets.Type.displayCutout());

          /* black behind the system bars, white behind our content */
          final LayerDrawable background = new LayerDrawable(new Drawable[] {
              new ColorDrawable(Color.BLACK),
              new ColorDrawable(Color.WHITE),
            });
          background.setLayerInset(1, i.left, i.top, i.right, i.bottom);
          v.setBackground(background);

          v.setPadding(i.left, i.top, i.right, i.bottom);
          return WindowInsets.CONSUMED;
        }
      });

    /* use light icons on the black background */
    final WindowInsetsController controller = window.getInsetsController();
    if (controller != null)
      controller.setSystemBarsAppearance(0,
                                         WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS |
                                         WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
  }
}
