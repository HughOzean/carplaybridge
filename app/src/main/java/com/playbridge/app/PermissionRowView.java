package com.playbridge.app;

import android.content.Context;
import android.graphics.Typeface;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Keep permission rows mounted when lifecycle callbacks refresh the same state. */
final class PermissionRowView extends LinearLayout {
  private final View divider;
  private final LinearLayout row;
  private final TextView heading, detail, link;

  PermissionRowView(Context context) {
    super(context);
    setOrientation(VERTICAL);
    divider = new View(context);
    divider.setBackgroundColor(context.getColor(R.color.border));
    addView(divider, new LayoutParams(-1, dp(1)));
    row = new LinearLayout(context);
    row.setGravity(Gravity.CENTER_VERTICAL);
    row.setPadding(0, dp(10), 0, dp(10));
    row.setMinimumHeight(dp(64));
    row.setBackgroundResource(R.drawable.bg_touch_feedback);
    LinearLayout words = new LinearLayout(context);
    words.setOrientation(VERTICAL);
    heading = new TextView(context);
    heading.setTextSize(13);
    heading.setTextColor(context.getColor(R.color.text));
    heading.setTypeface(Typeface.create("sans-serif-medium", 0));
    words.addView(heading);
    detail = new TextView(context);
    detail.setTextSize(11);
    detail.setTextColor(context.getColor(R.color.muted));
    detail.setPadding(0, dp(4), dp(12), 0);
    words.addView(detail);
    row.addView(words, new LayoutParams(0, -2, 1));
    link = new TextView(context);
    link.setTextSize(12);
    link.setTextColor(context.getColor(R.color.badge_text));
    row.addView(link, new LayoutParams(-2, -2));
    addView(row, new LayoutParams(-1, -2));
  }

  private int dp(int value) {
    return Math.round(value * getResources().getDisplayMetrics().density);
  }

  private static void text(TextView view, String value) {
    if (!value.contentEquals(view.getText())) view.setText(value);
  }

  void update(String title, String consequence, String cta, Runnable click) {
    text(heading, title);
    text(detail, consequence);
    text(link, cta + " ›");
    row.setOnClickListener(v -> click.run());
    row.setContentDescription(title + ". " + consequence + ". " + cta);
  }

  void first(boolean first) { divider.setVisibility(first ? GONE : VISIBLE); }
}
