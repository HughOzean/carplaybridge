package com.playbridge.app;

import android.content.Context;
import android.animation.ValueAnimator;
import android.graphics.*;
import android.util.AttributeSet;
import android.view.View;

/** Phone to CarPlay display, drawn as a small vector without bitmap assets. */
public final class ConnectionVisual extends View {
  private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
  private final Path route = new Path();
  private final ValueAnimator signal = ValueAnimator.ofFloat(0f, 1f);
  private boolean waiting, streaming;
  private float progress;
  private long lastDraw;
  private int color(int id) { return getContext().getColor(id); }

  public ConnectionVisual(Context context, AttributeSet attrs) {
    super(context, attrs);
    route.moveTo(133, 101); route.lineTo(160, 101);
    route.lineTo(160, 62); route.lineTo(197, 62);
    signal.setDuration(1800);
    signal.setInterpolator(new android.view.animation.LinearInterpolator());
    signal.setRepeatCount(ValueAnimator.INFINITE);
    signal.addUpdateListener(value -> {
      progress = (float) value.getAnimatedValue();
      long now = android.os.SystemClock.uptimeMillis();
      if (now - lastDraw >= 32) {
        lastDraw = now;
        invalidate();
      }
    });
  }

  void state(boolean connected, boolean active) {
    boolean nextStreaming = active && connected;
    if (streaming != nextStreaming) signal.cancel();
    streaming = nextStreaming;
    waiting = active && !connected;
    signal.setDuration(streaming ? 2600 : 1800);
    setAlpha(connected || active ? 1f : 0.6f);
    updateAnimation();
    invalidate();
  }

  private void updateAnimation() {
    if (signal == null) return;
    boolean play = (waiting || streaming) && isAttachedToWindow() && isShown()
        && getWindowVisibility() == VISIBLE && ValueAnimator.areAnimatorsEnabled();
    if (play && !signal.isStarted()) signal.start();
    else if (!play && signal.isStarted()) {
      signal.cancel();
      progress = 0;
      invalidate();
    }
  }

  @Override protected void onAttachedToWindow() {
    super.onAttachedToWindow();
    updateAnimation();
  }

  @Override public void onVisibilityAggregated(boolean visible) {
    super.onVisibilityAggregated(visible);
    updateAnimation();
  }

  @Override protected void onWindowVisibilityChanged(int visibility) {
    super.onWindowVisibilityChanged(visibility);
    // View can receive this callback before its constructor finishes.
    if (signal != null) updateAnimation();
  }

  @Override protected void onDetachedFromWindow() {
    signal.cancel();
    progress = 0;
    super.onDetachedFromWindow();
  }

  private void signalAlpha(float offset) {
    if (waiting && signal.isStarted()) {
      float wave = (float) (0.5 + 0.5 * Math.cos((progress - offset) * Math.PI * 2));
      paint.setAlpha(Math.round(65 + 190 * wave));
    }
  }

  private void line(float x, float y, float xx, float yy) { drawing.drawLine(x,y,xx,yy,paint); }
  private Canvas drawing;
  @Override protected void onDraw(Canvas canvas) {
    super.onDraw(canvas);
    drawing = canvas;
    canvas.save();
    float scale = Math.min(getWidth() / 320f, getHeight() / 158f);
    canvas.translate((getWidth() - 320 * scale) / 2, (getHeight() - 158 * scale) / 2);
    canvas.scale(scale, scale);
    int accent = color(streaming ? R.color.connected_accent : R.color.accent);
    // Landscape car display, with navigation and media panes.
    paint.setStyle(Paint.Style.FILL);
    paint.setColor(color(R.color.art_fill));
    canvas.drawRoundRect(108, 35, 266, 123, 13, 13, paint);
    paint.setStyle(Paint.Style.STROKE);
    paint.setStrokeWidth(1.6f);
    paint.setColor(color(R.color.art_stroke));
    canvas.drawRoundRect(108, 35, 266, 123, 13, 13, paint);
    paint.setColor(color(R.color.art_line));

    paint.setStyle(Paint.Style.FILL);
    paint.setColor(color(R.color.art_panel));
    canvas.drawRoundRect(118, 45, 212, 113, 6, 6, paint);
    paint.setColor(color(R.color.art_tile));
    canvas.drawRoundRect(218, 45, 256, 76, 5, 5, paint);
    paint.setColor(accent);
    canvas.drawRoundRect(225, 53, 249, 56, 1.5f, 1.5f, paint);
    paint.setColor(color(R.color.art_line));
    canvas.drawRoundRect(225, 62, 243, 65, 1.5f, 1.5f, paint);
    canvas.drawRoundRect(218, 83, 256, 113, 5, 5, paint);
    if (streaming) {
      paint.setColor(accent);
      for (int n = 0; n < 4; n++) {
        float wave = signal.isStarted()
            ? (float) (0.5 + 0.5 * Math.sin(progress * Math.PI * 2 + n * 1.2)) : 0.5f;
        float height = 6 + 14 * wave;
        canvas.drawRoundRect(225 + n * 7, 108 - height, 228 + n * 7, 108, 1.5f, 1.5f, paint);
      }
    }
    // A single route, rather than a busy map mockup.
    paint.setStyle(Paint.Style.STROKE);
    paint.setStrokeJoin(Paint.Join.ROUND);
    paint.setStrokeCap(Paint.Cap.ROUND);
    paint.setStrokeWidth(2.4f);
    paint.setColor(color(R.color.art_line));
    line(124, 70, 201, 70); line(146, 49, 146, 107); line(186, 49, 186, 107);
    paint.setColor(accent);
    canvas.drawPath(route, paint);
    paint.setStyle(Paint.Style.FILL);
    canvas.drawCircle(197,62,3.5f,paint);
    // Phone shares the route's accent, tying both devices together.
    paint.setColor(color(R.color.art_fill));
    canvas.drawRoundRect(57, 62, 98, 137, 9, 9, paint);
    paint.setStyle(Paint.Style.STROKE);
    paint.setColor(color(R.color.art_stroke)); paint.setStrokeWidth(1.6f);
    canvas.drawRoundRect(57, 62, 98, 137, 9, 9, paint);
    paint.setColor(color(R.color.art_line)); line(71, 69, 84, 69); line(71, 129, 84, 129);
    paint.setColor(accent); paint.setStrokeWidth(2.3f);
    signalAlpha(0.28f);
    canvas.drawArc(65, 89, 90, 113, 220, 100, false, paint);
    paint.setAlpha(255);
    signalAlpha(0.12f);
    canvas.drawArc(70, 95, 85, 110, 220, 100, false, paint);
    paint.setAlpha(255);
    paint.setStyle(Paint.Style.FILL); canvas.drawCircle(77.5f, 106, 2, paint);
    paint.setColor(waiting || streaming ? accent : color(R.color.art_stroke));
    for (int n=0; n<3; n++) {
      signalAlpha(0.4f + n * 0.14f);
      canvas.drawCircle(102+n*4, 91, 1.2f, paint);
      paint.setAlpha(255);
    }
    canvas.restore();
    drawing = null;

  }
}
