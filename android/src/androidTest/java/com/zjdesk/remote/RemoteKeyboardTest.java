package com.zjdesk.remote;

import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Test;
import org.junit.runner.RunWith;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

@RunWith(AndroidJUnit4.class)
public final class RemoteKeyboardTest {
    @Test public void eachCommitIsForwardedImmediately() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            Fixture fixture = new Fixture();
            fixture.input.commitText("A", 1);
            assertEquals(Arrays.asList("A"), fixture.text);
            fixture.input.commitText("b 1!", 1);
            assertEquals(Arrays.asList("A", "b 1!"), fixture.text);
            assertEquals("", fixture.input.getTextBeforeCursor(10, 0).toString());
        });
    }

    @Test public void compositionIsForwardedOnceWhenConfirmed() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            Fixture fixture = new Fixture();
            fixture.input.setComposingText("te", 1);
            fixture.input.setComposingText("tes", 1);
            assertTrue(fixture.text.isEmpty());
            fixture.input.commitText("test", 1);
            fixture.input.finishComposingText();
            fixture.input.setComposingText("abc", 1);
            fixture.input.finishComposingText();
            assertEquals(Arrays.asList("test", "abc"), fixture.text);
        });
    }

    @Test public void largeCommitKeepsOnlyTheFirst128Characters() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            Fixture fixture = new Fixture();
            String prefix = String.join("", Collections.nCopies(128, "a"));
            fixture.input.commitText(prefix + "last", 1);
            fixture.input.commitText("b", 1);
            assertEquals(Arrays.asList(prefix, "b"), fixture.text);
        });
    }

    @Test public void deletionAndEnterAreForwardedAsKeys() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            Fixture fixture = new Fixture();
            fixture.input.commitText("AB", 1);
            fixture.input.deleteSurroundingText(1, 0);
            fixture.input.deleteSurroundingTextInCodePoints(0, 1);
            fixture.input.performEditorAction(EditorInfo.IME_ACTION_NONE);
            assertEquals(Arrays.asList(KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_FORWARD_DEL,
                    KeyEvent.KEYCODE_ENTER), fixture.keys);
        });
    }

    @Test public void committedLineBreaksAreForwardedAsEnter() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            Fixture fixture = new Fixture();
            fixture.input.commitText("\n", 1);
            fixture.input.commitText("\r", 1);
            fixture.input.commitText("\r\n", 1);
            assertEquals(Collections.nCopies(3, KeyEvent.KEYCODE_ENTER), fixture.keys);
            assertTrue(fixture.text.isEmpty());
        });
    }

    @Test public void closedConnectionCannotForwardTextOrDelete() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
            Fixture fixture = new Fixture();
            fixture.input.setComposingText("draft", 1);
            fixture.input.closeConnection();
            assertFalse(fixture.input.commitText("late", 1));
            assertFalse(fixture.input.deleteSurroundingText(1, 0));
            assertTrue(fixture.text.isEmpty());
            assertTrue(fixture.keys.isEmpty());
        });
    }

    private static final class Fixture {
        final List<String> text = new ArrayList<>();
        final List<Integer> keys = new ArrayList<>();
        final InputConnection input;

        Fixture() {
            RemoteKeyboard keyboard = new RemoteKeyboard(
                    InstrumentationRegistry.getInstrumentation().getTargetContext(), text::add, keys::add);
            keyboard.setVisibility(View.VISIBLE);
            assertTrue(keyboard.requestFocus());
            input = keyboard.onCreateInputConnection(new EditorInfo());
        }
    }
}
