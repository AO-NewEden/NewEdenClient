// SPDX-License-Identifier: GPL-3.0-only
#include "import_editor.h"

#include "playfield_scene.h"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_settings.hpp>
#include <godot_cpp/classes/editor_toaster.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <cstdint>

namespace neweden {

namespace {

const char *const MenuEntry = "Import Playfields...";

// Where the editor keeps the game's folder. That is in game/.godot, so it's never committed.
const char *const Section = "neweden";
const char *const FolderKey = "game_folder";

const char *const PlayfieldFolder = "res://playfields/"; // see playfieldScene()

godot::Label *label(const char *text)
{
    auto *result = memnew(godot::Label);
    result->set_text(text);
    return result;
}

} // namespace

ImportDialog::ImportDialog()
{
    set_title("Import Playfields");
    set_ok_button_text("Import");
    get_cancel_button()->set_text("Close");
    set_hide_on_ok(false);
    set_exclusive(false); // so that the editor can be used meanwhile
    set_process(false);

    m_folder = memnew(godot::LineEdit);
    m_folder->set_placeholder("The folder of your Anarchy Online installation");
    m_folder->set_h_size_flags(godot::Control::SIZE_EXPAND_FILL);
    m_browse = memnew(godot::Button);
    m_browse->set_text("Browse...");
    m_browse->connect("pressed", callable_mp(this, &ImportDialog::browse));
    auto *folder = memnew(godot::HBoxContainer);
    folder->add_child(m_folder);
    folder->add_child(m_browse);

    m_playfield = memnew(godot::SpinBox);
    m_playfield->set_min(1);
    m_playfield->set_max(UINT32_MAX);
    m_playfield->set_value(670);
    m_all = memnew(godot::CheckBox);
    m_all->set_text("All outdoor playfields (about 15 minutes and 3.5 GB)");
    m_all->connect("pressed", callable_mp(this, &ImportDialog::updateControls));
    auto *playfield = memnew(godot::HBoxContainer);
    playfield->add_child(m_playfield);
    playfield->add_child(m_all);

    auto *choices = memnew(godot::GridContainer);
    choices->set_columns(2);
    choices->add_child(label("Game folder"));
    choices->add_child(folder);
    choices->add_child(label("Playfield"));
    choices->add_child(playfield);

    m_progress = memnew(godot::ProgressBar);
    m_log = memnew(godot::RichTextLabel);
    m_log->set_v_size_flags(godot::Control::SIZE_EXPAND_FILL);
    m_log->set_scroll_follow(true);
    m_log->set_selection_enabled(true);
    m_log->set_focus_mode(godot::Control::FOCUS_CLICK);

    auto *all = memnew(godot::VBoxContainer);
    all->add_child(choices);
    all->add_child(m_progress);
    all->add_child(m_log);
    add_child(all);

    m_folders = memnew(godot::FileDialog);
    m_folders->set_file_mode(godot::FileDialog::FILE_MODE_OPEN_DIR);
    m_folders->set_access(godot::FileDialog::ACCESS_FILESYSTEM);
    m_folders->connect("dir_selected", callable_mp(m_folder, &godot::LineEdit::set_text));
    add_child(m_folders);

    m_stop = add_button("Stop");
    m_stop->connect("pressed", callable_mp(this, &ImportDialog::stop));
    connect("confirmed", callable_mp(this, &ImportDialog::start));
    updateControls();
}

void ImportDialog::_bind_methods()
{
}

void ImportDialog::_notification(int what)
{
    if (what == NOTIFICATION_EXIT_TREE && m_process)
        godot::OS::get_singleton()->kill(m_process);
}

void ImportDialog::open()
{
    auto *editor = godot::EditorInterface::get_singleton();
    if (!m_process) {
        if (m_folder->get_text().is_empty())
            m_folder->set_text(
                    editor->get_editor_settings()->get_project_metadata(Section, FolderKey, ""));
        // The playfield that is being edited is the likeliest one.
        const godot::Node *edited = editor->get_edited_scene_root();
        const godot::String path = edited ? edited->get_scene_file_path() : godot::String();
        const godot::String number = path.get_file().get_basename();
        if (path.begins_with(PlayfieldFolder) && number.is_valid_int())
            m_playfield->set_value(double(number.to_int()));
    }
    popup_centered(godot::Vector2i(800, 500) * editor->get_editor_scale());
}

void ImportDialog::browse()
{
    m_folders->set_current_dir(m_folder->get_text());
    m_folders->popup_centered_ratio(0.8f);
}

void ImportDialog::start()
{
    if (m_process)
        return;
    m_playfield->apply(); // what is typed, if Enter wasn't pressed
    const godot::String folder = m_folder->get_text().strip_edges();
    const auto playfield = std::int64_t(m_playfield->get_value());
    m_scene = m_all->is_pressed() ? godot::String() : playfieldScene(std::uint32_t(playfield));
    m_log->clear();
    m_progress->set_value(0);
    if (folder.is_empty()) {
        addLine("Choose the folder of your Anarchy Online installation first.");
        return;
    }
    godot::EditorInterface::get_singleton()->get_editor_settings()->set_project_metadata(
            Section, FolderKey, folder);

    godot::PackedStringArray arguments{"--headless", "--path",
                                       godot::ProjectSettings::get_singleton()->globalize_path(
                                               "res://"),
                                       "res://import.tscn", "--", "--game=" + folder};
    if (!m_scene.is_empty())
        arguments.push_back(godot::vformat("--playfield=%d", playfield));
    auto *os = godot::OS::get_singleton();
    const godot::Dictionary process =
            os->execute_with_pipe(os->get_executable_path(), arguments, false);
    if (process.is_empty()) {
        addLine("Godot can't be started a second time to import.");
        return;
    }
    m_process = process["pid"];
    m_output = {process["stdio"], {}};
    m_errors = {process["stderr"], {}};
    addLine(m_scene.is_empty() ? godot::String("Importing all outdoor playfields.")
                               : godot::vformat("Importing playfield %d.", playfield));
    set_process(true);
    updateControls();
}

void ImportDialog::stop()
{
    if (!m_process)
        return;
    godot::OS::get_singleton()->kill(m_process);
    end("Stopped. Import the last playfield again, as it may be incomplete.");
}

void ImportDialog::_process(double)
{
    if (!m_process)
        return;
    auto *os = godot::OS::get_singleton();
    const bool isRunning = os->is_process_running(m_process); // before the last of it is read
    read(m_output);
    read(m_errors);
    if (isRunning)
        return;
    if (os->get_process_exit_code(m_process) != 0)
        end("The import failed; see above.");
    else if (m_scene.is_empty())
        end("All outdoor playfields are imported.");
    else
        end(godot::vformat("Finished. The playfield is %s.", m_scene));
}

void ImportDialog::read(Output &output)
{
    constexpr int AtOnce = 4096;
    while (true) {
        const godot::PackedByteArray some = output.pipe->get_buffer(AtOnce);
        if (some.is_empty())
            break;
        output.unfinished.append(reinterpret_cast<const char *>(some.ptr()),
                                 std::size_t(some.size()));
    }
    std::size_t start = 0;
    for (std::size_t end; (end = output.unfinished.find('\n', start)) != std::string::npos;
         start = end + 1) {
        const std::string bytes = output.unfinished.substr(start, end - start);
        const godot::String line = godot::String::utf8(bytes.c_str()).strip_edges(false);
        if (line.strip_edges().begins_with("at: ")) // the place in the source of a message
            continue;
        addLine(line);
        // "Playfield 540, 1 of 335", as it starts with one
        const godot::PackedStringArray count = line.get_slice(", ", 1).split(" of ");
        if (line.begins_with("Playfield ") && count.size() == 2 && count[0].is_valid_int()
            && count[1].is_valid_int()) {
            m_progress->set_max(double(count[1].to_int()));
            m_progress->set_value(double(count[0].to_int() - 1));
        }
    }
    output.unfinished.erase(0, start);
}

void ImportDialog::end(const godot::String &result)
{
    m_process = 0;
    m_output = {};
    m_errors = {};
    set_process(false);
    addLine(result);
    if (!is_visible())
        godot::EditorInterface::get_singleton()->get_editor_toaster()->push_toast(result);
    updateScenes();
    updateControls();
}

// Shows what is new in the scenes that are open, and in the list of files.
void ImportDialog::updateScenes()
{
    auto *editor = godot::EditorInterface::get_singleton();
    const godot::PackedStringArray unsaved = editor->get_unsaved_scenes();
    for (const godot::String &path : editor->get_open_scenes()) {
        if (m_scene.is_empty() ? !path.begins_with(PlayfieldFolder) : path != m_scene)
            continue;
        if (unsaved.has(path)) // reloading would lose the changes
            addLine(godot::vformat("%s has changes that aren't saved. Save it, close it and open it "
                                   "again to see what was imported.", path));
        else
            editor->reload_scene_from_path(path);
    }
    editor->get_resource_filesystem()->scan();
}

void ImportDialog::updateControls()
{
    const bool isRunning = m_process != 0;
    m_folder->set_editable(!isRunning);
    m_browse->set_disabled(isRunning);
    m_all->set_disabled(isRunning);
    m_playfield->set_editable(!isRunning && !m_all->is_pressed());
    get_ok_button()->set_disabled(isRunning);
    m_stop->set_disabled(!isRunning);
    m_progress->set_visible(isRunning);
    // One playfield has no steps to count.
    m_progress->set_indeterminate(!m_all->is_pressed());
}

void ImportDialog::addLine(const godot::String &line)
{
    m_log->add_text(line + godot::String("\n"));
}

void ImportEditor::_bind_methods()
{
}

void ImportEditor::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE) {
        m_dialog = memnew(ImportDialog);
        godot::EditorInterface::get_singleton()->get_base_control()->add_child(m_dialog);
        add_tool_menu_item(MenuEntry, callable_mp(this, &ImportEditor::openDialog));
    } else if (what == NOTIFICATION_EXIT_TREE) {
        remove_tool_menu_item(MenuEntry);
        m_dialog->queue_free();
        m_dialog = nullptr;
    }
}

void ImportEditor::openDialog()
{
    m_dialog->open();
}

} // namespace neweden
