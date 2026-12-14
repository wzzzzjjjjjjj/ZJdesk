package com.zjdesk.remote;

import android.app.Instrumentation;
import android.content.Intent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.widget.FrameLayout;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Test;
import org.junit.runner.RunWith;

import java.util.ArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

@RunWith(AndroidJUnit4.class)
public final class RemoteVideoTest {
    @Test public void desktopRecreatesItsLayerAndKeepsInputInViewportCoordinates() throws InterruptedException {
        Instrumentation test = InstrumentationRegistry.getInstrumentation();
        Intent intent = new Intent(test.getTargetContext(), RemoteActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        RemoteActivity activity = (RemoteActivity) test.startActivitySync(intent);
        try {
            for (int width : new int[]{1920, 1440}) {
                CountDownLatch created = new CountDownLatch(1);
                CountDownLatch destroyed = new CountDownLatch(1);
                ArrayList<View> views = new ArrayList<>();
                test.runOnMainSync(() -> {
                    activity.state("等待画面", true, true, false);
                    activity.getWindow().getDecorView().findViewsWithText(views,
                            "远程桌面画面", View.FIND_VIEWS_WITH_CONTENT_DESCRIPTION);
                    assertEquals(1, views.size());
                    FrameLayout viewport = (FrameLayout) views.get(0);
                    SurfaceHolder holder = ((SurfaceView) viewport.getChildAt(0)).getHolder();
                    holder.addCallback(new SurfaceHolder.Callback() {
                        @Override public void surfaceCreated(SurfaceHolder surface) { created.countDown(); }
                        @Override public void surfaceChanged(SurfaceHolder surface, int format, int w, int h) {}
                        @Override public void surfaceDestroyed(SurfaceHolder surface) {
                            surface.removeCallback(this);
                            destroyed.countDown();
                        }
                    });
                    if (holder.getSurface().isValid()) created.countDown();
                });
                assertTrue("Video surface was not created", created.await(5, TimeUnit.SECONDS));
                test.runOnMainSync(() -> {
                    FrameLayout viewport = (FrameLayout) views.get(0);
                    SurfaceView surface = (SurfaceView) viewport.getChildAt(0);
                    assertTrue(surface.getHolder().getSurface().isValid());
                    assertTrue(viewport.getWidth() > 0 && viewport.getHeight() > 0);
                    activity.setVideoSize(width, 1080);
                    assertEquals(1f, viewport.getScaleX(), 0f);
                    assertEquals(1f, viewport.getScaleY(), 0f);
                    float fit = Math.min(viewport.getWidth() / (float) width, viewport.getHeight() / 1080f);
                    assertEquals(width * fit, surface.getWidth() * surface.getScaleX(), 0.5f);
                    assertEquals(1080 * fit, surface.getHeight() * surface.getScaleY(), 0.5f);
                    activity.state("断开", false, false, false);
                    assertFalse(surface.isShown());
                });
                assertTrue("Video surface was not destroyed", destroyed.await(5, TimeUnit.SECONDS));
            }
        } finally {
            test.runOnMainSync(activity::finish);
        }
    }
}
