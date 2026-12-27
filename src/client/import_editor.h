// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/progress_bar.hpp>
#include <godot_cpp/classes/rich_text_label.hpp>
#include <godot_cpp/classes/spin_box.hpp>

#include <string>

namespace neweden {

// Asks for the game's folder and a playfield, or all of them, and runs PlayfieldImporter for that in a
// second Godot, so that the editor can still be used. That goes on while the dialog is closed, but not
// once the editor is.
class ImportDialog : public godot::ConfirmationDialog
{
    GDCLASS(ImportDialog, godot::ConfirmationDialog)

public:
    ImportDialog();
    void open();
    void _process(double seconds) override;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    // What the importer writes to one of its two outputs.
    struct Output
    {
        godot::Ref<godot::FileAccess> pipe;
        std::string unfinished; // the start of a line
    };

    void browse();
    void start();
    void stop();
    void read(Output &output);
    void end(const godot::String &result);
    void updateScenes();
    void updateControls();
    void addLine(const godot::String &line);

    godot::LineEdit *m_folder;
    godot::FileDialog *m_folders;
    godot::Button *m_browse;
    godot::SpinBox *m_playfield;
    godot::CheckBox *m_all;
    godot::ProgressBar *m_progress;
    godot::RichTextLabel *m_log;
    godot::Button *m_stop;

    int m_process = 0; // its number, or 0 if none runs
    Output m_output, m_errors;
    godot::String m_scene; // the one that is imported, or nothing for all of them
};

// Adds the dialog to the editor's menu Project > Tools.
class ImportEditor : public godot::EditorPlugin
{
    GDCLASS(ImportEditor, godot::EditorPlugin)

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    void openDialog();

    ImportDialog *m_dialog = nullptr;
};

} // namespace neweden
