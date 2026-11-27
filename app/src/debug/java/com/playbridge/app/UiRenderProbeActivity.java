package com.playbridge.app;

import android.app.Activity;
import android.app.Application;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.util.Log;
import android.view.View;
import android.widget.LinearLayout;
import java.util.ArrayList;
import java.util.List;

/** UI regression: repeated resume/intent refreshes must preserve mounted setup rows. */
public final class UiRenderProbeActivity extends Activity {
  private Application.ActivityLifecycleCallbacks callbacks;
  private boolean tested;

  @Override public void onCreate(Bundle state) {
    super.onCreate(state);
    if (!BuildConfig.UI_PREVIEW) { finish(); return; }
    callbacks = new Application.ActivityLifecycleCallbacks() {
      public void onActivityResumed(Activity activity) {
        if (!(activity instanceof MainActivity) || tested) return;
        tested = true;
        MainActivity main = (MainActivity) activity;
        main.findViewById(android.R.id.content).postDelayed(() -> verify(main), 200);
      }
      public void onActivityCreated(Activity a, Bundle b) {}
      public void onActivityStarted(Activity a) {}
      public void onActivityPaused(Activity a) {}
      public void onActivityStopped(Activity a) {}
      public void onActivitySaveInstanceState(Activity a, Bundle b) {}
      public void onActivityDestroyed(Activity a) {}
    };
    getApplication().registerActivityLifecycleCallbacks(callbacks);
    startActivity(new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        .putExtra("previewSource", "androidauto")
        .putExtra("previewState", "waiting"));
  }

  private void verify(MainActivity main) {
    LinearLayout card = main.findViewById(R.id.permission_card);
    List<View> rows = new ArrayList<>();
    for (int i = 0; i < card.getChildCount(); ++i) rows.add(card.getChildAt(i));
    if (rows.isEmpty()) throw new AssertionError("Expected source preparation row");
    int[] before = new int[2];
    main.findViewById(R.id.connection_card).getLocationOnScreen(before);
    for (int i = 0; i < 12; ++i) main.onNewIntent(main.getIntent());
    new Handler(getMainLooper()).postDelayed(() -> {
      if (card.getChildCount() != rows.size()) throw new AssertionError("Setup rows changed unexpectedly");
      for (int i = 0; i < rows.size(); ++i)
        if (card.getChildAt(i) != rows.get(i)) throw new AssertionError("Unchanged setup row was rebuilt");
      int[] after = new int[2];
      main.findViewById(R.id.connection_card).getLocationOnScreen(after);
      if (before[0] != after[0] || before[1] != after[1]) throw new AssertionError("Unchanged home layout moved");
      Log.i("PlayBridgeTest", "PASS coalesced home refresh, stable permission rows and anchored phone card");
      getApplication().unregisterActivityLifecycleCallbacks(callbacks);
      callbacks = null;
      main.finish();
      finish();
    }, 100);
  }

  @Override public void onDestroy() {
    if (callbacks != null) getApplication().unregisterActivityLifecycleCallbacks(callbacks);
    super.onDestroy();
  }
}
