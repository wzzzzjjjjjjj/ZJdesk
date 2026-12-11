package com.zjdesk.remote;

import android.content.Context;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

import java.util.function.Consumer;
import java.util.function.IntConsumer;

final class RemoteKeyboard extends View {
    private static final int MAX_TEXT_LENGTH = 128;

    private final Consumer<String> onText;
    private final IntConsumer onKey;
    private InputConnection connection;

    RemoteKeyboard(Context context, Consumer<String> onText, IntConsumer onKey) {
        super(context);
        this.onText = onText;
        this.onKey = onKey;
        setFocusableInTouchMode(true);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setVisibility(INVISIBLE);
    }

    @Override public boolean onCheckIsTextEditor() {
        return true;
    }

    @Override public InputConnection onCreateInputConnection(EditorInfo info) {
        info.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        info.imeOptions = EditorInfo.IME_ACTION_NONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING | EditorInfo.IME_FLAG_FORCE_ASCII;
        info.initialSelStart = info.initialSelEnd = 0;
        BaseInputConnection input = new BaseInputConnection(this, true) {
            private boolean active() {
                return connection == this && hasFocus();
            }

            private void forwardText() {
                Editable buffer = getEditable();
                if (buffer.length() == 0) return;
                String text = buffer.toString();
                buffer.clear();
                switch (text) {
                    case "\n", "\r", "\r\n" -> onKey.accept(KeyEvent.KEYCODE_ENTER);
                    default -> onText.accept(text);
                }
            }

            @Override public boolean commitText(CharSequence text, int newCursorPosition) {
                if (!active()) return false;
                super.commitText(text, newCursorPosition);
                forwardText();
                return true;
            }

            @Override public boolean finishComposingText() {
                super.finishComposingText();
                if (active()) forwardText();
                return true;
            }

            @Override public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                if (!active()) return false;
                if (getEditable().length() != 0)
                    return super.deleteSurroundingText(beforeLength, afterLength);
                for (int i = 0; i < Math.min(beforeLength, 128); i++) onKey.accept(KeyEvent.KEYCODE_DEL);
                for (int i = 0; i < Math.min(afterLength, 128); i++) onKey.accept(KeyEvent.KEYCODE_FORWARD_DEL);
                return true;
            }

            @Override public boolean deleteSurroundingTextInCodePoints(int beforeLength, int afterLength) {
                if (!active()) return false;
                if (getEditable().length() != 0)
                    return super.deleteSurroundingTextInCodePoints(beforeLength, afterLength);
                return deleteSurroundingText(beforeLength, afterLength);
            }

            @Override public boolean performEditorAction(int actionCode) {
                if (!active()) return false;
                finishComposingText();
                onKey.accept(KeyEvent.KEYCODE_ENTER);
                return true;
            }

            @Override public boolean sendKeyEvent(KeyEvent event) {
                return active() && super.sendKeyEvent(event);
            }

            @Override public void closeConnection() {
                if (connection == this) connection = null;
                super.closeConnection();
            }
        };
        input.getEditable().setFilters(new InputFilter[]{new InputFilter.LengthFilter(MAX_TEXT_LENGTH)});
        connection = input;
        return input;
    }

    @Override protected void onFocusChanged(boolean focused, int direction, android.graphics.Rect oldFocus) {
        if (!focused) connection = null;
        super.onFocusChanged(focused, direction, oldFocus);
    }
}
