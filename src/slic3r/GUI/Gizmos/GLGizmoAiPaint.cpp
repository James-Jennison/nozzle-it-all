#include "libslic3r/ColorPlan.hpp"
#include "GLGizmoAiPaint.hpp"

#include "GLGizmosManager.hpp"
#include "slic3r/GUI/Camera.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GLShader.hpp"
#include "slic3r/GUI/GLTexture.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/MeshUtils.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Preferences.hpp"
#include "slic3r/GUI/SemanticPaintDialog.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Color.hpp"
#include "libslic3r/ColorDecomposeRecipe.hpp"
#include "libslic3r/FilamentMixer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "libslic3r/Utils.hpp"

#include <map>
#include <boost/filesystem.hpp>
#include <boost/format.hpp>
#include <optional>

#include <imgui/imgui.h>
#include <imgui/imgui_stdlib.h> // std::string for text fields
#include <wx/display.h>
#include <wx/event.h>
#include <wx/glcanvas.h>
#include <wx/utils.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <thread>

namespace Slic3r {
namespace GUI {

namespace SP = Slic3r::SemanticPaint;

namespace {
constexpr auto k_flash = std::chrono::milliseconds(1200); // how long a picked part is shown in the highlight colour
const ColorRGBA k_highlight{1.f, 0.f, 0.9f, 1.f};
const ImVec4    k_warning{0.95f, 0.6f, 0.1f, 1.f};
constexpr int   k_view_size = 768; // the pictures' side in pixels; the service gives a marked feature's place in these

// Standing guidance that goes with every question, ahead of the user's own hint.
const char *const k_guidance =
    "Prefer a coherent, natural palette. Segment tints are identification labels, not suggested paint colours. Do not use every "
    "available filament merely because it is available. Use accent colours only when the views clearly support them; do not invent "
    "decorative patches. A geometric segment may cross a semantic feature: when uncertain keep the dominant body colour. Keep "
    "matching features consistent across all views. The user's requested style takes precedence.";

std::vector<SP::FilamentInfo> current_filaments()
{
    std::vector<SP::FilamentInfo> out;
    const DynamicPrintConfig     &cfg     = wxGetApp().preset_bundle->project_config;
    const auto                   *colours = cfg.option<ConfigOptionStrings>("filament_colour");
    const auto                   *types   = cfg.option<ConfigOptionStrings>("filament_type");
    const size_t                  n       = colours ? colours->values.size() : 0;
    for (size_t i = 0; i < n; ++i) {
        SP::FilamentInfo f;
        f.index     = int(i) + 1;
        f.color_hex = colours->values[i];
        f.type      = types && i < types->values.size() ? types->values[i] : std::string();
        // The preset's name is for the project's color rules (a part kept on its spool); it is not part of the question.
        if (const auto &presets = wxGetApp().preset_bundle->filament_presets; i < presets.size())
            f.preset = ColorPlan::spool_name(presets[i]);
        const auto *is_mixed   = cfg.option<ConfigOptionBools>("filament_is_mixed");
        const auto *components = cfg.option<ConfigOptionStrings>("filament_mixed_components");
        if (is_mixed && i < is_mixed->values.size() && is_mixed->values[i] && components && i < components->values.size()) {
            std::string of;
            const std::vector<unsigned int> parts = parse_mixed_components(components->values[i]);
            for (size_t k = 0; k < parts.size(); ++k)
                of += (k == 0 ? "" : k + 1 == parts.size() ? " and " : ", ") + std::to_string(parts[k]);
            f.mixed_of = of;
        }
        out.push_back(f);
    }
    return out;
}

// The selected object's printable parts, or none.
std::vector<ModelVolume *> selected_parts(int *object_idx = nullptr)
{
    std::vector<ModelVolume *> out;
    const int                  idx   = wxGetApp().obj_list()->get_selected_obj_idx();
    Model                     &model = wxGetApp().model();
    if (object_idx != nullptr)
        *object_idx = idx;
    if (idx < 0 || idx >= int(model.objects.size()))
        return out;
    for (ModelVolume *volume : model.objects[size_t(idx)]->volumes)
        if (volume->is_model_part())
            out.push_back(volume);
    return out;
}
} // namespace

GLGizmoAiPaint::GLGizmoAiPaint(GLCanvas3D &parent, const std::string &icon_filename, unsigned int sprite_id)
    : GLGizmoBase(parent, icon_filename, sprite_id), m_shared(std::make_shared<Shared>()), m_alive(std::make_shared<std::atomic<bool>>(true))
{}

GLGizmoAiPaint::~GLGizmoAiPaint()
{
    // A question still out is told to stop, and its answer finds nobody to give it to.
    m_alive->store(false);
    {
        std::lock_guard<std::mutex> lock(m_shared->gate);
        m_shared->alive = false;
    }
    if (m_cancel)
        m_cancel->store(true);
    // Its thread is given a moment to end what it started (a command and its temporary folder, a request), so that
    // closing the application does not leave them behind. A command is ended within a tenth of a second of being
    // told, a request within about a second.
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (m_shared->running.load() > 0 && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
}

float GLGizmoAiPaint::notices_right_margin() const
{
    return m_panel_left < 0.f ? 0.f : std::max(0.f, float(m_parent.get_canvas_size().get_width()) - m_panel_left);
}

std::string GLGizmoAiPaint::on_get_name() const { return _u8L("AI auto-paint"); }

bool GLGizmoAiPaint::on_is_activable() const { return m_draft != nullptr || can_run_semantic_paint(); }

CommonGizmosDataID GLGizmoAiPaint::on_get_requirements() const { return CommonGizmosDataID(int(CommonGizmosDataID::SelectionInfo)); }

wxString GLGizmoAiPaint::not_ready() const
{
    const SemanticPaintSettings &s       = m_settings;
    const bool                   command = s.provider == "command", openai = s.provider == "openai";
    const bool                   nowhere = semantic_paint_recipient(s).empty();
    if (selected_parts().empty())
        return _L("Select one object first.");
    if (current_filaments().size() < 2)
        return _L("Add at least two filaments first; there is nothing to choose between with one.");
    if (s.provider.empty())
        return _L("No AI service is set up, so nothing can be sent. Choose one under AI settings.");
    if (command && nowhere)
        return _L("No command is set. Enter one under AI settings.");
    if (openai && nowhere)
        return _L("No server address is set. Enter one under AI settings.");
    if (openai && s.model.empty())
        return _L("No model is set. Choose one under AI settings. It must be one that accepts pictures.");
    if (!semantic_paint_not_ready(s).empty())
        return _L("A server that takes an API key must be reached over HTTPS, so the key is never sent in the clear. Change this under AI settings.");
    return {};
}

wxString GLGizmoAiPaint::goes_to() const
{
    const SemanticPaintSettings &s         = m_settings;
    const wxString               recipient = from_u8(semantic_paint_recipient(s));
    if (s.provider == "command" && !recipient.empty())
        return s.model.empty() ?
            format_wxstr(_L("Goes to: the program \"%1%\" on this computer. Where that program sends it, and which model answers, is "
                            "decided by the program and how you have set it up."), recipient) :
            format_wxstr(_L("Goes to: the program \"%1%\" on this computer, asked for the model \"%2%\". Where that program sends it is "
                            "decided by the program and how you have set it up."), recipient, from_u8(s.model));
    if (s.provider == "openai" && !recipient.empty())
        return s.model.empty() ? format_wxstr(_L("Goes to: the server at %1%."), recipient) :
                                 format_wxstr(_L("Goes to: the server at %1%, model \"%2%\"."), recipient, from_u8(s.model));
    return _L("Goes to: nowhere yet.");
}

namespace {
// Where answers are kept by the question they answered, and who is asked: the provider, its command, model and
// server (never the key's value), so that another service or model is asked afresh.
std::string answers_dir() { return (boost::filesystem::path(data_dir()) / "nia" / "autopaint-answers").string(); }
std::string asker(const SemanticPaintSettings &s) { return s.provider + "\n" + s.command + "\n" + s.model + "\n" + s.endpoint; }
bool        answered_before(const SemanticPaintSettings &s, const std::string &prompt, const std::vector<std::string> &png)
{
    return SP::stored_answer(answers_dir(), SP::question_key(asker(s), prompt, png)).has_value();
}
} // namespace

void GLGizmoAiPaint::prepare()
{
    if (m_busy || !not_ready().empty())
        return;
    int                              object_idx = -1;
    const std::vector<ModelVolume *> volumes    = selected_parts(&object_idx);
    if (volumes.empty())
        return;
    wxBusyCursor wait;
    auto         draft = std::make_unique<Draft>();
    draft->object_idx  = object_idx;
    draft->object      = wxGetApp().model().objects[size_t(object_idx)];
    draft->filaments   = current_filaments();
    // All parts go into one mesh (volume transforms applied, instance ignored). Parts share no vertices, so a segment never
    // spans two parts, and each part owns a contiguous range of faces that is used to split the answer back up.
    for (const ModelVolume *volume : volumes) {
        TriangleMesh mesh = volume->mesh();
        mesh.transform(volume->get_matrix());
        const int offset = int(draft->mesh.vertices.size());
        draft->first_face.push_back(draft->mesh.indices.size());
        draft->mesh.vertices.insert(draft->mesh.vertices.end(), mesh.its.vertices.begin(), mesh.its.vertices.end());
        for (const stl_triangle_vertex_indices &t : mesh.its.indices)
            draft->mesh.indices.emplace_back(t(0) + offset, t(1) + offset, t(2) + offset);
    }
    draft->first_face.push_back(draft->mesh.indices.size());
    draft->seg = SP::segment_mesh(draft->mesh);
    auto png   = std::make_shared<std::vector<std::string>>();
    for (const SP::View &view : SP::default_views()) {
        draft->labelled.emplace_back();
        draft->images.push_back(SP::render_view(draft->mesh, draft->seg, view, k_view_size, &draft->labelled.back()));
        draft->view_names.push_back(view.name);
        png->push_back(SP::encode_png(draft->images.back()));
    }
    draft->png = std::move(png);
    // The question with the standing guidance and the user's own hint; the hint is said to come first.
    const std::string hint = into_u8(from_u8(m_hint).Trim().Trim(false));
    draft->hint     = hint.empty() ? std::string(k_guidance) : std::string(k_guidance) + "\n" + hint;
    draft->base_seg = draft->seg;
    // The filament the object is printed in where it is not painted, when all its parts have the same one.
    int base = volumes.front()->extruder_id();
    for (const ModelVolume *volume : volumes)
        if (volume->extruder_id() != base)
            base = 0;
    draft->prompt = SP::build_prompt(draft->seg, draft->filaments, draft->object->name, draft->view_names, draft->hint, draft->labelled, k_view_size,
                                     std::max(base, 0));
    draft->first_stored = answered_before(m_settings, draft->prompt, *draft->png);
    m_textures.clear();
    m_close_textures.clear();
    m_draft = std::move(draft);
    m_status.clear();
    m_step = Step::Review;
}


void GLGizmoAiPaint::send(bool fresh)
{
    if (m_busy || m_draft == nullptr || (m_step != Step::Review && m_step != Step::CloseUps) || !semantic_paint_not_ready(m_settings).empty())
        return;
    const bool second = m_step == Step::CloseUps;
    if (second && (m_draft->close_png == nullptr || m_draft->close_prompt.empty()))
        return;
    const std::string &question = second ? m_draft->close_prompt : m_draft->prompt;
    const auto        &pictures = second ? m_draft->close_png : m_draft->png;
    const std::string  key      = SP::question_key(asker(m_settings), question, *pictures);
    // The same question gets the answer it got before, so that the draft does not change from one asking to the next.
    if (!fresh)
        if (std::optional<std::string> kept = SP::stored_answer(answers_dir(), key)) {
            m_pending_key.clear();
            m_asked_fresh = false;
            if (!second) // the close-up question then keeps what the first one was
                m_draft->used_stored = true;
            SemanticPaintReply reply;
            reply.ok   = true;
            reply.text = std::move(*kept);
            on_reply(reply);
            return;
        }
    m_draft->used_stored = false; // a new answer: the draft may differ from last time
    m_pending_key        = key; // empty when the question could not be hashed: the answer is then not kept
    m_asked_fresh        = true;
    m_busy = true;
    m_status.clear();
    const unsigned asked = ++m_asked;
    auto           cancel = std::make_shared<std::atomic<bool>>(false);
    m_cancel              = cancel;
    // The thread holds nothing of this tool but what it was given; the answer comes back on the main thread and is
    // dropped when the tool is gone or the question was given up meanwhile.
    m_shared->running.fetch_add(1);
    std::thread([this, shared = m_shared, cancel, asked, settings = m_settings, text = second ? m_draft->close_prompt : m_draft->prompt,
                 png = second ? m_draft->close_png : m_draft->png] {
        SemanticPaintReply reply = semantic_paint_query(settings, text, *png, cancel.get());
        {
            // With the tool gone nobody takes the answer, and the application may be closing: it is not touched then.
            // The tool cannot go between this look and the hand-over, for its destructor waits at the same gate.
            std::lock_guard<std::mutex> lock(shared->gate);
            if (shared->alive)
                wxGetApp().CallAfter([this, shared, asked, reply = std::move(reply)] {
                    // On the main thread, where the tool is also destroyed: `alive` up means `this` is there.
                    if (shared->alive && asked == m_asked)
                        on_reply(reply);
                });
        }
        shared->running.fetch_sub(1);
    }).detach();
}

void GLGizmoAiPaint::stop_waiting()
{
    ++m_asked;
    if (m_cancel)
        m_cancel->store(true);
    m_busy = false;
}

void GLGizmoAiPaint::on_reply(const SemanticPaintReply &reply)
{
    m_busy   = false;
    m_settle = 3;
    m_parent.set_as_dirty();
    m_parent.request_extra_frame();
    if (m_draft == nullptr || (m_step != Step::Review && m_step != Step::CloseUps))
        return;
    if (!reply.ok) {
        m_status = format_wxstr(_L("Failed: %1%"), from_u8(reply.error));
        return;
    }
    if (m_step == Step::CloseUps) {
        const auto answer = SP::parse_closeups(reply.text, m_draft->closeups, m_draft->filaments.size());
        if (!answer) {
            m_status = _L("The answer could not be understood. Try again, or go on without the close-ups.");
            return;
        }
        if (m_asked_fresh && !SP::store_answer(answers_dir(), m_pending_key, reply.text))
            m_draft->not_kept = true;
        m_pending_key.clear();
        m_asked_fresh = false;
        finish_draft(&*answer);
        return;
    }
    auto parsed = SP::parse_suggestion(reply.text, m_draft->seg.segments.size(), m_draft->filaments.size(), m_draft->view_names);
    if (!parsed) {
        m_status = _L("The answer could not be understood. Try again or choose another model under AI settings.");
        return;
    }
    if (m_asked_fresh && !SP::store_answer(answers_dir(), m_pending_key, reply.text))
        m_draft->not_kept = true;
    m_pending_key.clear();
    m_asked_fresh = false;
    // A part that no picture numbers was not asked about: it takes the filament of the part around it.
    parsed->filament = SP::follow_neighbours(m_draft->mesh, m_draft->seg, std::move(parsed->filament),
                                             SP::unseen_segments(m_draft->seg.segments.size(), m_draft->labelled), &parsed->color);
    m_draft->first = std::move(*parsed);
    // Marked features that have pieces of their own (an eye with a pupil) are too small in the whole-model pictures
    // for the service to have seen the pieces. Close-ups of them make a second question, which is shown before it is sent.
    m_draft->closeups.clear();
    m_draft->close_images.clear();
    m_draft->close_names.clear();
    m_close_textures.clear();
    std::vector<std::vector<int>> numbers;
    auto                          png = std::make_shared<std::vector<std::string>>();
    {
        wxBusyCursor wait;
        for (SP::CloseUp &closeup : SP::find_closeups(m_draft->mesh, m_draft->first, SP::default_views(), k_view_size, &m_draft->seg)) {
            std::vector<int> shown;
            auto [bare, numbered] = SP::render_closeup(m_draft->mesh, closeup, k_view_size, &shown, &closeup.looks);
            if (shown.size() < 2)
                continue; // nothing to tell apart in it
            const std::string number = std::to_string(m_draft->closeups.size() + 1);
            // TRN the name under a close-up picture; %1% is the close-up's number
            m_draft->close_names.push_back(into_u8(format_wxstr(_L("%1%: shape"), number)));
            m_draft->close_names.push_back(into_u8(format_wxstr(_L("%1%: pieces"), number)));
            png->push_back(SP::encode_png(bare));
            png->push_back(SP::encode_png(numbered));
            m_draft->close_images.push_back(std::move(bare));
            m_draft->close_images.push_back(std::move(numbered));
            numbers.push_back(std::move(shown));
            m_draft->closeups.push_back(std::move(closeup));
        }
    }
    if (m_draft->closeups.empty()) {
        finish_draft(nullptr);
        return;
    }
    m_draft->close_png    = std::move(png);
    m_draft->close_prompt = SP::build_closeup_prompt(m_draft->closeups, numbers, m_draft->filaments, m_draft->first.object, m_draft->hint, &m_draft->first,
                                                     k_view_size);
    m_draft->close_stored = answered_before(m_settings, m_draft->close_prompt, *m_draft->close_png);
    m_status.clear();
    m_step = Step::CloseUps;
}


void GLGizmoAiPaint::make_mixes(const std::vector<std::string> &wanted)
{
    // A part the service gave a colour no slot has gets a mix of the loaded filaments for it, worked out by the slicer's
    // own colour mixing: an existing fixed mix of the same recipe is taken as it is, a new one is proposed (shown first,
    // added on Apply; the Owner, 2026-12-08: "Yes, shown first").
    m_draft->mixes.clear();
    m_draft->far_colours.clear();
    // A colour asked for that the closest the loaded filaments make is still far from is a different colour, and the user
    // is told (choose_loaded_filament_or_mix, kColorDecomposeFar: measured with the slicer's mixer on red, green, white,
    // yellow and on red, green, yellow, black).
    auto note_far = [&](const std::string &asked, const std::string &made) {
        if (std::none_of(m_draft->far_colours.begin(), m_draft->far_colours.end(), [&](const auto &f) { return f.first == asked; }))
            m_draft->far_colours.emplace_back(asked, made);
    };
    std::vector<ColorDecomposePhysicalFilament> physical;
    for (const SP::FilamentInfo &f : m_draft->filaments) {
        ColorDecomposePhysicalFilament p;
        p.color_hex      = f.color_hex;
        p.type           = f.type;
        p.is_mixed       = !f.mixed_of.empty();
        p.filament_index = unsigned(f.index);
        physical.push_back(p);
    }
    const DynamicPrintConfig &project = wxGetApp().preset_bundle->project_config;
    for (size_t i = 0; i < wanted.size() && i < m_draft->suggested.size(); ++i) {
        ColorDecomposeRgb target;
        if (m_draft->suggested[i] != 0 || wanted[i].empty() || !color_decompose_hex_to_rgb(wanted[i], target))
            continue;
        const ColorDecomposeChoice choice = choose_loaded_filament_or_mix(wanted[i], physical, wxGetApp().preset_bundle->prints.get_edited_preset().config.opt_bool("enable_mixed_color_sublayer"));
        if (!choice.decided)
            continue;
        if (choice.is_far)
            note_far(wanted[i], choice.made_hex);
        if (choice.components.empty()) { // a loaded filament
            m_draft->suggested[i] = int(choice.filament_index);
            continue;
        }
        GLGizmoAiPaint::Draft::Mix mix;
        mix.components = choice.components;
        mix.ratios     = choice.ratios;
        if (const int existing = find_fixed_mixed_filament(project, mix.components, mix.ratios); existing >= 0) {
            m_draft->suggested[i] = existing + 1;
            continue;
        }
        size_t at = 0;
        while (at < m_draft->mixes.size() && (m_draft->mixes[at].components != mix.components || m_draft->mixes[at].ratios != mix.ratios))
            ++at;
        if (at == m_draft->mixes.size()) {
            mix.color_hex  = choice.made_hex;
            mix.wanted_hex = wanted[i];
            m_draft->mixes.push_back(std::move(mix));
        }
        m_draft->suggested[i] = -1 - int(at);
    }
}

namespace {
// The paint states the draft draws the slots in: one per extruder colour, as many as a painted facet can hold. The
// proposed mixes come after them, and the highlight after those.
size_t paint_slots() { return std::min(wxGetApp().plater()->get_extruders_colors().size(), size_t(EnforcerBlockerType::ExtruderMax)); }
} // namespace

int GLGizmoAiPaint::state_of(int choice) const
{
    if (choice >= 0)
        return choice;
    // A proposed mix: counted from the same slots the draft is drawn with (rebuild), never from the filament list,
    // which can be longer than the states a facet holds.
    return int(paint_slots()) + (-choice);
}

void GLGizmoAiPaint::finish_draft(const SP::CloseUpAnswer *answer)
{
    SP::Suggestion suggestion = m_draft->first;
    m_draft->not_done.clear();
    m_draft->seg              = m_draft->base_seg;
    // A feature the service marked becomes a part of its own, after the numbered ones.
    m_draft->first_spot = m_draft->seg.segments.size();
    m_draft->face_part  = m_draft->seg.face_segment;
    if (answer != nullptr) {
        // The first answer's marks that stay, the close-ups' pieces, then the features the close-up marked itself.
        m_draft->patches = SP::apply_closeup_answer(m_draft->mesh, m_draft->seg, suggestion, m_draft->closeups, *answer, SP::default_views(), k_view_size,
                                                    &m_draft->filaments, &m_draft->not_placed);
        m_draft->not_done = answer->not_done;
        m_draft->left_out = answer->left_out;
        if (!answer->notes.empty())
            suggestion.notes += (suggestion.notes.empty() ? "" : " ") + answer->notes;
    } else
    {
        m_draft->patches  = SP::apply_spots(m_draft->mesh, m_draft->seg, suggestion, SP::default_views(), k_view_size, nullptr, &m_draft->not_placed);
        m_draft->left_out = 0;
    }
    m_draft->suggested = std::move(suggestion.filament);
    m_draft->suggested.resize(m_draft->seg.segments.size(), 0);
    make_mixes(suggestion.color);
    m_draft->notes   = std::move(suggestion.notes);
    m_draft->names   = std::move(suggestion.name);
    m_draft->unsure  = std::move(suggestion.unsure);
    m_draft->subject = std::move(suggestion.object);
    apply_color_rules();
    m_choice         = m_draft->suggested;
    m_tidy           = true;
    m_show_original  = false;
    m_show_views     = false;
    m_selected       = -1;
    m_flash_until    = {};
    m_raycaster      = std::make_unique<MeshRaycaster>(TriangleMesh(m_draft->mesh));
    m_selectors.clear();
    m_status.clear();
    m_dirty  = true;
    m_settle = 3;
    m_step   = Step::Draft;
    m_parent.set_as_dirty();
}

void GLGizmoAiPaint::open_settings()
{
    // The settings are a window of their own, opened once this frame is drawn. They can rebuild the whole interface
    // (a language change does), so this tool is touched afterwards only if it is still there.
    wxGetApp().CallAfter([this, alive = m_alive] {
        wxGetApp().open_preferences(PreferencesTab::AI, "ai_services_provider");
        if (alive->load()) {
            m_settings = semantic_paint_load_settings(*wxGetApp().app_config);
            m_settle   = 3;
            m_parent.set_as_dirty();
        }
    });
}

std::vector<ModelVolume *> GLGizmoAiPaint::parts() const
{
    std::vector<ModelVolume *> out;
    if (m_draft == nullptr)
        return out;
    const Model &model = wxGetApp().model();
    if (m_draft->object_idx < 0 || size_t(m_draft->object_idx) >= model.objects.size() || model.objects[size_t(m_draft->object_idx)] != m_draft->object)
        return out;
    for (ModelVolume *volume : model.objects[size_t(m_draft->object_idx)]->volumes)
        if (volume->is_model_part())
            out.push_back(volume);
    // The same parts with the same faces, or the draft no longer belongs to this object.
    if (out.size() + 1 != m_draft->first_face.size())
        return {};
    for (size_t p = 0; p < out.size(); ++p)
        if (out[p]->mesh().its.indices.size() != m_draft->first_face[p + 1] - m_draft->first_face[p])
            return {};
    return out;
}

std::vector<int> GLGizmoAiPaint::faces(size_t *tidied) const
{
    // The parts as they were split, without the marked features: those are painted over this as round patches.
    std::vector<int> out(m_draft->face_part.size(), 0);
    for (size_t f = 0; f < out.size(); ++f)
        if (const int part = m_draft->face_part[f]; part >= 0 && size_t(part) < m_choice.size())
            out[f] = state_of(m_choice[size_t(part)]);
    size_t           changed = 0;
    if (m_tidy) {
        const std::vector<int> cleaned = SP::clean_paint_boundaries(m_draft->mesh, out);
        for (size_t f = 0; f < out.size(); ++f)
            changed += cleaned[f] != out[f];
        out = cleaned;
    }
    if (tidied != nullptr)
        *tidied = changed;
    // "Everything below N mm is one color": the faces that low all get the filament most of them have (the plinth and its top).
    if (const auto plan = current_color_plan(); plan.has_value() && !m_draft->mesh.vertices.empty() && out.size() == m_draft->mesh.indices.size()) {
        float lowest = m_draft->mesh.vertices.front().z();
        for (const Vec3f &v : m_draft->mesh.vertices)
            lowest = std::min(lowest, v.z());
        for (const ColorPlan::Rule &rule : plan->rules) {
            if (rule.kind != ColorPlan::Rule::Kind::OneColor || rule.below_mm <= 0.)
                continue;
            std::map<int, size_t> count;
            std::vector<size_t>   low;
            for (size_t f = 0; f < out.size(); ++f) {
                const auto &t = m_draft->mesh.indices[f];
                const float z = (m_draft->mesh.vertices[t[0]].z() + m_draft->mesh.vertices[t[1]].z() + m_draft->mesh.vertices[t[2]].z()) / 3.f;
                if (z - lowest < float(rule.below_mm)) {
                    low.push_back(f);
                    ++count[out[f]];
                }
            }
            int    best = 0;
            size_t most = 0;
            for (const auto &[state, n] : count)
                if (state > 0 && n > most) { best = state; most = n; }
            if (best > 0)
                for (const size_t f : low)
                    out[f] = best;
        }
    }
    return out;
}

std::optional<ColorPlan::Plan> GLGizmoAiPaint::current_color_plan() const
{
    const Model &model = wxGetApp().plater()->model();
    if (model.model_info == nullptr)
        return std::nullopt;
    const auto found = model.model_info->metadata_items.find(ColorPlan::k_metadata_key);
    if (found == model.model_info->metadata_items.end())
        return std::nullopt;
    return ColorPlan::from_json(found->second);
}

void GLGizmoAiPaint::apply_color_rules()
{
    const auto plan = current_color_plan();
    if (!plan.has_value() || plan->rules.empty() || m_draft == nullptr)
        return;
    std::vector<ColorPlan::Slot> slots;
    for (const SemanticPaint::FilamentInfo &f : m_draft->filaments)
        slots.push_back({f.index, f.preset.empty() ? f.name : f.preset, f.color_hex, !f.mixed_of.empty()});
    std::vector<std::string> wanted;
    for (const Draft::Mix &mix : m_draft->mixes)
        wanted.push_back(mix.wanted_hex.empty() ? mix.color_hex : mix.wanted_hex);
    wxString note;
    for (const ColorPlan::Change &change : ColorPlan::enforce(plan->rules, m_draft->names, m_draft->suggested, slots, wanted)) {
        wxString sentence;
        switch (change.kind) {
        // TRN %1% is a part of the model, %2% the name of a spool.
        case ColorPlan::Change::Kind::KeptOnSpool: sentence = format_wxstr(_L("%1% is kept on %2%, as the rule says."), from_u8(change.part), from_u8(change.spool)); break;
        // TRN %1% is a part of the model.
        case ColorPlan::Change::Kind::MadePlain:   sentence = format_wxstr(_L("%1% was given a mix; it is on a plain filament, as the rule says."), from_u8(change.part)); break;
        // TRN %1% and %2% are parts of the model.
        case ColorPlan::Change::Kind::SameFilament: sentence = format_wxstr(_L("%1% and %2% were given the same filament, against the rule: change one in the list."), from_u8(change.part), from_u8(change.other)); break;
        }
        note += (note.IsEmpty() ? wxString() : wxString(" ")) + sentence;
    }
    m_draft->rules_note = into_u8(note);
}

void GLGizmoAiPaint::rebuild()
{
    m_dirty = false;
    m_selectors.clear();
    const std::vector<ModelVolume *> volumes = parts();
    if (volumes.empty())
        return;
    const std::vector<int> face_filament = faces(&m_tidied);
    m_assigned = size_t(std::count_if(face_filament.begin(), face_filament.end(), [](int slot) { return slot > 0; }));

    const std::vector<ColorRGBA> extruders = wxGetApp().plater()->get_extruders_colors();
    const size_t                 slots     = paint_slots();
    // A picked part is shown for a moment in a colour of its own, where there is a free state for one.
    const bool   flash           = m_selected >= 0 && std::chrono::steady_clock::now() < m_flash_until &&
                         slots + std::min(m_draft->mixes.size(), size_t(EnforcerBlockerType::ExtruderMax)) < size_t(EnforcerBlockerType::ExtruderMax);
    // A proposed mix is drawn in its predicted colour, in a state after the slots; the highlight comes after those.
    const size_t mixes           = std::min(m_draft->mixes.size(), size_t(EnforcerBlockerType::ExtruderMax) - std::min(slots, size_t(EnforcerBlockerType::ExtruderMax)));
    const size_t highlight_state = slots + mixes + 1;
    m_flash_drawn                = flash;

    for (size_t p = 0; p < volumes.size(); ++p) {
        const ModelVolume *volume = volumes[p];
        size_t             own    = volume->extruder_id() > 0 ? size_t(volume->extruder_id() - 1) : 0;
        if (own >= extruders.size())
            own = 0;
        std::vector<ColorRGBA> colors;
        colors.push_back(extruders.empty() ? ColorRGBA{0.7f, 0.7f, 0.7f, 1.f} : extruders[own]);
        colors.insert(colors.end(), extruders.begin(), extruders.begin() + slots);
        for (size_t m = 0; m < mixes; ++m) {
            ColorRGBA c = ColorRGBA{0.5f, 0.5f, 0.5f, 1.f};
            decode_color(m_draft->mixes[m].color_hex, c);
            colors.push_back(c);
        }
        if (flash)
            colors.push_back(k_highlight);

        auto selector = std::make_unique<TriangleSelectorPatch>(volume->mesh(), colors, 0.2f);
        // The paint the part has is loaded first: a face kept as it is shows it, however finely it was painted.
        if (!volume->mmu_segmentation_facets.empty())
            selector->deserialize(volume->mmu_segmentation_facets.get_data(), false, EnforcerBlockerType(slots));
        const size_t first = m_draft->first_face[p];
        const bool flash_part = flash && size_t(m_selected) < m_draft->first_spot;
        for (size_t f = first; f < m_draft->first_face[p + 1]; ++f) {
            if (flash_part && m_draft->face_part[f] == m_selected)
                selector->set_facet(int(f - first), EnforcerBlockerType(highlight_state));
            else if (!m_show_original && face_filament[f] > 0 && size_t(face_filament[f]) <= slots + mixes)
                selector->set_facet(int(f - first), EnforcerBlockerType(face_filament[f]));
        }
        // The marked features, in order: a later one goes over an earlier one. A feature the fill found edges for is
        // painted face by face: its outline is the model's own edges, and nothing beside it is touched. One with no
        // edges is painted as a ball with the round brush's own means, which split triangles along its edge, so that
        // its outline is a circle and not the triangles' zigzag.
        const Transform3d to_object = volume->get_matrix();
        Transform3d       no_move   = to_object;
        no_move.translation()       = Vec3d::Zero();
        const size_t      last      = m_draft->first_face[p + 1];
        for (const SP::SpotPatch &patch : m_draft->patches) {
            if (patch.faces.empty() || size_t(patch.segment) >= m_choice.size())
                continue;
            // A feature painted by its faces can lie on any part; a ball is started from its seed face's part.
            if (!patch.by_faces && (patch.seed_face < int(first) || patch.seed_face >= int(last)))
                continue;
            const int  slot  = state_of(m_choice[size_t(patch.segment)]);
            const bool shown = flash && patch.segment == m_selected;
            if (!shown && (m_show_original || slot <= 0 || size_t(slot) > slots + mixes))
                continue;
            const auto state = EnforcerBlockerType(shown ? highlight_state : size_t(slot));
            if (patch.by_faces) {
                for (const int f : patch.faces)
                    if (f >= int(first) && f < int(last))
                        selector->set_facet(f - int(first), state);
                continue;
            }
            const Vec3f center = (to_object.inverse() * patch.center.cast<double>()).cast<float>();
            selector->select_patch(patch.seed_face - int(first),
                                   std::make_unique<TriangleSelector::Sphere>(center, Vec3f(center + Vec3f::UnitZ()), patch.radius, to_object,
                                                                              TriangleSelector::ClippingPlane()),
                                   state, no_move, true);
        }
        selector->request_update_render_data();
        m_selectors.push_back(std::move(selector));
    }
}

void GLGizmoAiPaint::on_set_state()
{
    if (m_state == Off) {
        m_parent.toggle_model_objects_visibility(true);
        stop_waiting();
        m_selectors.clear();
        m_raycaster.reset();
        m_textures.clear();
        m_close_textures.clear();
        m_draft.reset();
        m_hint.clear();
        m_status.clear();
        m_step       = Step::Ask;
        m_show_views = false;
        m_pressed    = false;
    } else if (m_state == On) {
        // It opens at its first step, with the AI settings as they are now.
        m_step     = Step::Ask;
        m_settings = semantic_paint_load_settings(*wxGetApp().app_config);
        m_dirty    = true;
        m_parent.set_as_dirty();
    }
}

void GLGizmoAiPaint::data_changed(bool)
{
    // The model changed under the draft (an undo, a part removed, the object deleted): a draft that no longer fits is dropped.
    if (m_state == On && m_draft != nullptr && parts().empty())
        close();
    else
        m_dirty = true;
}

void GLGizmoAiPaint::close()
{
    // Opening the tool that is open closes it.
    GLGizmosManager &gizmos = m_parent.get_gizmos_manager();
    if (gizmos.get_current_type() == GLGizmosManager::EType::AiPaint)
        gizmos.open_gizmo(GLGizmosManager::EType::AiPaint);
}

void GLGizmoAiPaint::on_render()
{
    if (m_draft == nullptr || m_step != Step::Draft)
        return;
    const std::vector<ModelVolume *> volumes = parts();
    if (volumes.empty())
        return;
    if (m_flash_drawn && std::chrono::steady_clock::now() >= m_flash_until)
        m_dirty = true;
    if (m_dirty || m_selectors.size() != volumes.size())
        rebuild();
    if (m_selectors.size() != volumes.size())
        return;
    if (m_flash_drawn)
        m_parent.request_extra_frame(); // so the highlight is taken away when its time is up

    // The object's own drawing is replaced by the draft's while the tool is open.
    const ModelObject *object = m_draft->object;
    m_parent.toggle_model_objects_visibility(false, object);

    auto *shader = wxGetApp().get_shader("mm_gouraud");
    if (shader == nullptr)
        return;
    shader->start_using();
    const std::array<float, 4> no_clipping{0.f, 0.f, 1.f, FLT_MAX};
    const std::array<float, 2> z_range{-FLT_MAX, FLT_MAX};
    shader->set_uniform("clipping_plane", no_clipping);
    shader->set_uniform("z_range", z_range);
    glsafe(::glEnable(GL_DEPTH_TEST));
    glsafe(::glDisable(GL_CULL_FACE));

    const Camera      &camera      = wxGetApp().plater()->get_camera();
    const Transform3d &view_matrix = camera.get_view_matrix();
    for (const ModelInstance *instance : object->instances)
        for (size_t p = 0; p < volumes.size(); ++p) {
            const Transform3d trafo       = instance->get_transformation().get_matrix() * volumes[p]->get_matrix();
            const bool        left_handed = trafo.matrix().determinant() < 0.;
            if (left_handed)
                glsafe(::glFrontFace(GL_CW));
            shader->set_uniform("view_model_matrix", view_matrix * trafo);
            shader->set_uniform("projection_matrix", camera.get_projection_matrix());
            const Matrix3d view_normal_matrix = view_matrix.matrix().block(0, 0, 3, 3) * trafo.matrix().block(0, 0, 3, 3).inverse().transpose();
            shader->set_uniform("view_normal_matrix", view_normal_matrix);
            shader->set_uniform("volume_world_matrix", trafo);
            shader->set_uniform("volume_mirrored", left_handed);
            shader->set_uniform("slope.actived", false);
            shader->set_uniform("slope.volume_world_normal_matrix", static_cast<Matrix3f>(trafo.matrix().block(0, 0, 3, 3).inverse().transpose().cast<float>()));
            shader->set_uniform("slope.normal_z", 0.f);
            shader->set_uniform("slope.up_direction", Vec3f(0.f, 0.f, 1.f));
            m_selectors[p]->render(m_imgui, trafo);
            if (left_handed)
                glsafe(::glFrontFace(GL_CCW));
        }
    glsafe(::glEnable(GL_CULL_FACE));
    shader->stop_using();
}

bool GLGizmoAiPaint::on_mouse(const wxMouseEvent &mouse_event)
{
    // The view is left to turn and zoom as always. A press and release in one place is a click on a part.
    if (m_draft == nullptr || m_step != Step::Draft)
        return false;
    const Vec2d position(mouse_event.GetX(), mouse_event.GetY());
    if (mouse_event.LeftDown()) {
        m_press   = position;
        m_pressed = true;
    } else if (mouse_event.LeftUp() && m_pressed) {
        m_pressed = false;
        if ((position - m_press).norm() < 4.)
            pick(position);
    }
    return false;
}

void GLGizmoAiPaint::pick(const Vec2d &mouse_position)
{
    if (m_raycaster == nullptr || m_step != Step::Draft || parts().empty())
        return;
    const Camera &camera = wxGetApp().plater()->get_camera();
    for (const ModelInstance *instance : m_draft->object->instances) {
        Vec3f  hit, normal;
        size_t facet = 0;
        // The joined mesh already has each part's own transform, so only the instance's is applied.
        if (m_raycaster->unproject_on_mesh(mouse_position, instance->get_transformation().get_matrix(), camera, hit, normal, nullptr, &facet) &&
            facet < m_draft->seg.face_segment.size()) {
            m_selected           = m_draft->seg.face_segment[facet];
            m_scroll_to_selected = true;
            m_flash_until        = std::chrono::steady_clock::now() + k_flash;
            m_dirty              = true;
            m_parent.set_as_dirty();
            return;
        }
    }
}

void GLGizmoAiPaint::apply()
{
    const std::vector<ModelVolume *> volumes = parts();
    if (volumes.empty() || m_step != Step::Draft) {
        close();
        return;
    }
    // The new mixes the draft uses are added to the project first (an existing one of the same recipe is taken), and the
    // parts that use them are given their slots; a mix that cannot be added leaves its parts as they are, and the user
    // is told which colours those were.
    std::vector<std::string> not_mixed;
    // What each part was meant to look like and what its mix is predicted to print as, kept for the color plan before the
    // draft's mixes are turned into project slots.
    struct Intent
    {
        std::string wanted, predicted, recipe;
        int         components{1};
        double      least{1.};
    };
    std::vector<Intent> intent(m_choice.size());
    for (size_t i = 0; i < m_choice.size(); ++i)
        if (m_choice[i] < 0 && size_t(-1 - m_choice[i]) < m_draft->mixes.size()) {
            const Draft::Mix &mix = m_draft->mixes[size_t(-1 - m_choice[i])];
            intent[i].wanted      = mix.wanted_hex;
            intent[i].predicted   = mix.color_hex;
            intent[i].components  = int(mix.components.size());
            int least = 100;
            for (size_t k = 0; k < mix.components.size() && k < mix.ratios.size(); ++k) {
                intent[i].recipe += (k ? " + " : "") + std::to_string(mix.ratios[k]) + "% filament " + std::to_string(mix.components[k]);
                least = std::min(least, mix.ratios[k]);
            }
            intent[i].least = least / 100.;
        }
    if (!m_draft->mixes.empty()) {
        std::vector<int> slot_of(m_draft->mixes.size(), 0);
        for (size_t m = 0; m < m_draft->mixes.size(); ++m)
            if (std::find(m_choice.begin(), m_choice.end(), -1 - int(m)) != m_choice.end()) {
                const int idx = wxGetApp().sidebar().ensure_mixed_filament(m_draft->mixes[m].components, m_draft->mixes[m].ratios);
                slot_of[m]    = idx >= 0 ? idx + 1 : 0;
                if (idx < 0)
                    not_mixed.push_back(m_draft->mixes[m].wanted_hex.empty() ? m_draft->mixes[m].color_hex : m_draft->mixes[m].wanted_hex);
            }
        for (int &c : m_choice)
            if (c < 0)
                c = size_t(-1 - c) < slot_of.size() ? slot_of[size_t(-1 - c)] : 0;
        m_draft->mixes.clear();
        m_draft->filaments = current_filaments();
    }
    // What is written is the draft as it stands, without the comparison or a highlight.
    m_show_original = false;
    m_flash_until   = {};
    rebuild();
    if (m_selectors.size() != volumes.size())
        return;
    const int object_idx = m_draft->object_idx;
    Plater   *plater     = wxGetApp().plater();
    {
        Plater::TakeSnapshot snapshot(plater, _u8L("AI auto-paint"));
        for (size_t p = 0; p < volumes.size(); ++p)
            volumes[p]->mmu_segmentation_facets.set(*m_selectors[p]);
        // The plan of colors: what each painted part was meant to look like, kept with the project so that "How it will really
        // look" can show it against the colors the filaments are predicted to print. A part left as it was is not in it.
        ColorPlan::Plan plan;
        if (plater->model().model_info != nullptr)
            if (const auto found = plater->model().model_info->metadata_items.find(ColorPlan::k_metadata_key); found != plater->model().model_info->metadata_items.end())
                if (const auto kept = ColorPlan::from_json(found->second))
                { plan.reference = kept->reference; plan.rules = kept->rules; }
        const bool whole_layers = !wxGetApp().preset_bundle->prints.get_edited_preset().config.opt_bool("enable_mixed_color_sublayer");
        for (size_t i = 0; i < m_choice.size() && i < m_draft->first_spot; ++i) {
            const int slot = m_choice[i];
            if (slot <= 0 || size_t(slot) > m_draft->filaments.size() || i >= m_draft->seg.segments.size())
                continue;
            const SemanticPaint::FilamentInfo &filament = m_draft->filaments[size_t(slot - 1)];
            ColorPlan::Part                    part;
            part.name           = i < m_draft->names.size() && !m_draft->names[i].empty() ? m_draft->names[i] : "Part " + std::to_string(i + 1);
            part.slot           = slot;
            part.share          = m_draft->seg.segments[i].area_fraction;
            part.target_hex     = !intent[i].wanted.empty() ? intent[i].wanted : filament.color_hex;
            part.predicted_hex  = intent[i].predicted;
            part.recipe         = !intent[i].recipe.empty() ? intent[i].recipe : (filament.preset.empty() ? filament.name : filament.preset);
            part.mix_components = std::max(1, intent[i].components);
            part.least_share    = intent[i].least;
            part.whole_layers   = whole_layers;
            // The service's own word for the part: a miss on skin, face or hair counts for more. Names are the service's text.
            std::string lowered = part.name;
            std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            part.key = lowered.find("skin") != std::string::npos || lowered.find("face") != std::string::npos || lowered.find("hair") != std::string::npos;
            plan.parts.push_back(std::move(part));
        }
        if (!plan.parts.empty()) {
            if (plater->model().model_info == nullptr)
                plater->model().model_info = std::make_shared<ModelInfo>();
            plater->model().model_info->metadata_items[ColorPlan::k_metadata_key] = ColorPlan::to_json(plan);
        }
    }
    close();
    wxGetApp().obj_list()->update_info_items(size_t(object_idx));
    plater->changed_object(object_idx);
    if (!not_mixed.empty()) {
        std::string colors;
        for (const std::string &c : not_mixed)
            colors += (colors.empty() ? "" : ", ") + c + " (" + SP::color_name(c) + ")";
        // TRN %1% is a list of colours, each as "#RRGGBB (name)"
        WarningDialog(wxGetApp().mainframe,
                      format_wxstr(_L_PLURAL("This color could not be added as a mixed filament, and the parts given it were left as they were: %1%",
                                             "These colors could not be added as mixed filaments, and the parts given them were left as they were: %1%",
                                             not_mixed.size()),
                                   from_u8(colors)))
            .ShowModal();
    }
}

void GLGizmoAiPaint::on_render_input_window(float x, float y, float bottom_limit)
{
    if (m_draft != nullptr && parts().empty()) {
        close();
        return;
    }
    const float scale    = m_parent.get_scale();
    // The part of the plate that is on the screen: the application's window can be larger than a small screen, and the
    // panel is kept where it can be seen and reached.
    float canvas_w = float(m_parent.get_canvas_size().get_width()), canvas_h = float(m_parent.get_canvas_size().get_height());
    if (const wxGLCanvas *canvas = m_parent.get_wxglcanvas(); canvas != nullptr) {
        const float   factor = m_parent.get_canvas_size().get_scale_factor();
        const wxRect  screen = wxDisplay(canvas).GetClientArea();
        const wxPoint origin = canvas->GetScreenPosition();
        const float   seen_w = float(screen.GetRight() + 1 - origin.x) * factor, seen_h = float(screen.GetBottom() + 1 - origin.y) * factor;
        if (seen_w > m_imgui->scaled(15.f))
            canvas_w = std::min(canvas_w, seen_w);
        if (seen_h > m_imgui->scaled(15.f))
            canvas_h = std::min(canvas_h, seen_h);
    }
    // On a small screen the panel is narrower, and it is always wholly on the plate: its button can be far to the right.
    const float wrap = std::min(m_imgui->scaled(34.f), canvas_w * 0.55f);
    y = std::max(std::min(y, bottom_limit - ImGui::GetFrameHeight() * 22.f), 0.f);
    x = std::max(std::min(x, canvas_w - std::max(last_input_window_width, wrap + 4.f * ImGui::GetStyle().WindowPadding.x)), 0.f);
    m_panel_left = x;
    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 0.0f, 0.0f);
    // Never taller than the room under it: on a small screen the panel scrolls instead of running off the plate.
    const float room = canvas_h - y - ImGui::GetFrameHeight();
    m_panel_room     = std::max(room, ImGui::GetFrameHeight() * 8.f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.f, 0.f), ImVec2(FLT_MAX, std::max(room, ImGui::GetFrameHeight() * 8.f)));
    ImGuiWrapper::push_toolbar_style(scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f * scale));
    GizmoImguiBegin(get_name(), ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                    ImGuiWindowFlags_NoTitleBar);

    m_action         = Action::Nothing;
    // A fourth step, the close-ups, comes in only when the first answer marked features that have pieces of their own.
    const int steps  = m_draft != nullptr && !m_draft->closeups.empty() ? 4 : 3;
    const int number = m_step == Step::Ask ? 1 : m_step == Step::Review ? 2 : m_step == Step::CloseUps ? 3 : steps;
    m_imgui->text(format_wxstr(_L("AI auto-paint: step %1% of %2%"), number, steps));
    if (m_step == Step::Ask)
        render_ask(wrap);
    else if (m_step == Step::Review)
        render_review(wrap);
    else if (m_step == Step::CloseUps)
        render_closeups(wrap);
    else
        render_draft(wrap);

    GizmoImguiEnd();
    ImGui::PopStyleVar(1);
    ImGuiWrapper::pop_toolbar_style();

    // Acted on after the panel is finished: some of these end the tool or change what the panel holds.
    switch (m_action) {
    case Action::Prepare: prepare(); break;
    case Action::Send: send(false); break;
    case Action::AskAgain: send(true); break;
    case Action::StopWaiting: stop_waiting(); break;
    case Action::Back:
        stop_waiting();
        m_draft.reset();
        m_textures.clear();
        m_close_textures.clear();
        m_status.clear();
        m_step = Step::Ask;
        break;
    case Action::Settings: open_settings(); break;
    case Action::Apply: apply(); break;
    case Action::Close: close(); break;
    case Action::SkipCloseUps:
        stop_waiting();
        finish_draft(nullptr);
        break;
    default: break;
    }
    if (m_action != Action::Nothing)
        m_settle = 3;
    if (m_settle > 0) {
        --m_settle;
        m_parent.set_as_dirty();
        m_parent.request_extra_frame();
    }
}

void GLGizmoAiPaint::render_ask(float wrap)
{
    ImGui::PushTextWrapPos(wrap);
    m_imgui->text(_L("The model's surface is split into numbered parts by its shape. They are not guaranteed to be its meaningful parts. "
                     "You see the exact pictures and text before anything is sent, and the answer comes back as a draft on the model, to "
                     "check and correct before applying."));
    const std::vector<ModelVolume *> volumes = selected_parts();
    if (std::any_of(volumes.begin(), volumes.end(), [](const ModelVolume *v) { return !v->mmu_segmentation_facets.empty(); }))
        m_imgui->text_colored(k_warning, _L("This object already has color painting. In the draft, a part given a filament loses the "
                                            "painting it has, and a part kept as it is keeps it."));
    m_imgui->text(goes_to());
    ImGui::PopTextWrapPos();
    if (m_imgui->button(_L("AI settings")))
        m_action = Action::Settings;

    m_imgui->text(_L("Hint (optional)"));
    ImGui::SetNextItemWidth(wrap - ImGui::GetStyle().WindowPadding.x);
    ImGui::InputTextWithHint("##hint", _u8L("e.g. a goldfish, orange body, black eyes").c_str(), &m_hint);

    const wxString why = not_ready();
    if (!why.empty()) {
        ImGui::PushTextWrapPos(wrap);
        m_imgui->text_colored(k_warning, why);
        ImGui::PopTextWrapPos();
    }
    m_imgui->disabled_begin(!why.empty());
    ImGuiWrapper::push_confirm_button_style();
    if (m_imgui->button(_L("Show what will be sent")))
        m_action = Action::Prepare;
    ImGuiWrapper::pop_confirm_button_style();
    m_imgui->disabled_end();
    ImGui::SameLine();
    ImGuiWrapper::push_cancel_button_style();
    if (m_imgui->button(_L("Close")))
        m_action = Action::Close;
    ImGuiWrapper::pop_cancel_button_style();
}

void GLGizmoAiPaint::render_views(float wrap) { render_pictures(wrap, m_draft->images, m_draft->view_names, m_textures); }

void GLGizmoAiPaint::render_pictures(float wrap, const std::vector<SP::Image> &images, const std::vector<std::string> &names,
                                     std::vector<std::unique_ptr<GLTexture>> &textures)
{
    if (textures.size() != images.size()) {
        textures.clear();
        for (const SP::Image &image : images) {
            std::vector<unsigned char> rgba(size_t(image.width) * size_t(image.height) * 4, 255);
            for (size_t i = 0, n = size_t(image.width) * size_t(image.height); i < n; ++i)
                std::copy_n(image.rgb.begin() + i * 3, 3, rgba.begin() + i * 4);
            auto texture = std::make_unique<GLTexture>();
            // With smaller copies of itself: the pictures are drawn far smaller than they are sent.
            texture->load_from_raw_data(std::move(rgba), unsigned(image.width), unsigned(image.height), false, true);
            textures.push_back(std::move(texture));
        }
    }
    // One row of small pictures, so the panel fits a screen without scrolling (the Owner, 2026-12-08); pointing at one
    // shows it large.
    const float  gap     = ImGui::GetStyle().ItemSpacing.x;
    const size_t per_row = std::max<size_t>(1, std::min<size_t>(SP::default_views().size(), textures.size()));
    const float  side    = std::floor((wrap - ImGui::GetStyle().WindowPadding.x - float(per_row - 1) * gap) / float(per_row));
    for (size_t i = 0; i < textures.size(); ++i) {
        if (i % per_row != 0)
            ImGui::SameLine();
        ImGui::BeginGroup();
        const auto id = ImTextureID(intptr_t(textures[i]->get_id()));
        ImGui::Image(id, ImVec2(side, side));
        // Pointed at, a picture is shown large enough to read its numbers.
        if (ImGui::IsItemHovered()) {
            m_settle = std::max(m_settle, 1);
            ImGui::BeginTooltip();
            ImGui::Image(id, ImVec2(side * 5.f, side * 5.f));
            ImGui::EndTooltip();
        }
        if (i < names.size())
            ImGui::TextUnformatted(names[i].c_str());
        ImGui::EndGroup();
    }
}

void GLGizmoAiPaint::render_closeups(float wrap)
{
    const size_t count = m_draft->closeups.size();
    ImGui::PushTextWrapPos(wrap);
    m_imgui->text(format_wxstr(_L_PLURAL("The answer marked a feature that has pieces of its own in the model, too small to make out in the pictures of the "
                                         "whole model. To give each piece its filament, %1% close-up of it can be sent as a second question.",
                                         "The answer marked features that have pieces of their own in the model, too small to make out in the pictures of the "
                                         "whole model. To give each piece its filament, %1% close-ups of them can be sent as a second question.", count), count));
    m_imgui->text(_L("These pictures and the text under them are what NIA sends. A command-line program also gets the path of the temporary folder "
                     "holding them, and may add context of its own. Nothing is sent until you press Send. Point at a picture to see it larger."));
    ImGui::PopTextWrapPos();
    render_pictures(wrap, m_draft->close_images, m_draft->close_names, m_close_textures);
    ImGui::PushTextWrapPos(wrap);
    m_imgui->text(goes_to());
    m_imgui->text(_L("The text that is sent:"));
    ImGui::PopTextWrapPos();
    ImGui::InputTextMultiline("##closeprompt", &m_draft->close_prompt, ImVec2(wrap - ImGui::GetStyle().WindowPadding.x, ImGui::GetFrameHeight() * 5.f),
                              ImGuiInputTextFlags_ReadOnly);
    ImGui::PushTextWrapPos(wrap);
    if (m_settings.provider == "command")
        m_imgui->text(_L("The pictures are written to a temporary folder and their file names are added to this text."));
    if (m_busy)
        m_imgui->text(_L("Waiting for the answer… this can take up to a few minutes."));
    else if (!m_status.empty())
        m_imgui->text_colored(k_warning, m_status);
    ImGui::PopTextWrapPos();

    const size_t pictures = m_draft->close_images.size();
    send_buttons(wrap, m_draft->close_stored, pictures);
    ImGui::SameLine();
    ImGuiWrapper::push_cancel_button_style();
    if (m_busy) {
        if (m_imgui->button(_L("Stop waiting")))
            m_action = Action::StopWaiting;
    } else if (m_imgui->button(_L("Go on without them")))
        m_action = Action::SkipCloseUps;
    ImGuiWrapper::pop_cancel_button_style();
    if (m_busy)
        m_parent.request_extra_frame(); // so the answer is shown when it comes, without the pointer having to move
}

void GLGizmoAiPaint::send_buttons(float wrap, bool stored, size_t pictures)
{
    // A question answered before is answered the same way again unless the user asks again: the draft stays the same.
    if (stored && !m_busy) {
        ImGui::PushTextWrapPos(wrap);
        m_imgui->text(_L("This exact question was answered before. Using that answer gives the same result as last time; "
                         "Ask again sends it for a new answer, which is then kept in its place."));
        ImGui::PopTextWrapPos();
    }
    m_imgui->disabled_begin(m_busy);
    ImGuiWrapper::push_confirm_button_style();
    if (stored) {
        if (m_imgui->button(_L("Use the earlier answer")))
            m_action = Action::Send;
    } else if (m_imgui->button(format_wxstr(_L_PLURAL("Send this %1% picture", "Send these %1% pictures", pictures), pictures)))
        m_action = Action::Send;
    ImGuiWrapper::pop_confirm_button_style();
    if (stored) {
        ImGui::SameLine();
        if (m_imgui->button(_L("Ask again")))
            m_action = Action::AskAgain;
    }
    m_imgui->disabled_end();
}

void GLGizmoAiPaint::render_review(float wrap)
{
    ImGui::PushTextWrapPos(wrap);
    m_imgui->text(_L("These pictures and the text under them are what NIA sends. A command-line program also gets the path of the temporary folder "
                     "holding them, and may add context of its own. Nothing is sent until you press Send. Point at a picture to see it larger."));
    ImGui::PopTextWrapPos();
    render_views(wrap);
    ImGui::PushTextWrapPos(wrap);
    m_imgui->text(format_wxstr(_L_PLURAL("%1% numbered part.", "%1% numbered parts.", m_draft->seg.segments.size()), m_draft->seg.segments.size()));
    m_imgui->text(goes_to());
    m_imgui->text(_L("The text that is sent:"));
    ImGui::PopTextWrapPos();
    ImGui::InputTextMultiline("##prompt", &m_draft->prompt, ImVec2(wrap - ImGui::GetStyle().WindowPadding.x, ImGui::GetFrameHeight() * 4.f),
                              ImGuiInputTextFlags_ReadOnly);
    ImGui::PushTextWrapPos(wrap);
    if (m_settings.provider == "command")
        m_imgui->text(_L("The pictures are written to a temporary folder and their file names are added to this text."));
    if (m_busy)
        m_imgui->text(_L("Waiting for the answer… this can take up to a few minutes."));
    else if (!m_status.empty())
        m_imgui->text_colored(k_warning, m_status);
    ImGui::PopTextWrapPos();

    send_buttons(wrap, m_draft->first_stored, m_draft->images.size());
    ImGui::SameLine();
    ImGuiWrapper::push_cancel_button_style();
    if (m_busy) {
        if (m_imgui->button(_L("Stop waiting")))
            m_action = Action::StopWaiting;
    } else if (m_imgui->button(_L("Back")))
        m_action = Action::Back;
    ImGuiWrapper::pop_cancel_button_style();
    if (m_busy)
        m_parent.request_extra_frame(); // so the answer is shown when it comes, without the pointer having to move
}

void GLGizmoAiPaint::render_draft(float wrap)
{
    bool        changed  = false;
    const auto &segments = m_draft->seg.segments;

    // The parts list is what this panel is for: everything else is a short header, one row of "to check" chips whose
    // text opens on pointing or clicking (so opening one never pushes the list down), one row of options, and the list
    // takes the rest. The panel itself never scrolls; only the list does, and only where the screen is too small.
    ImGui::PushTextWrapPos(wrap);
    if (!m_draft->subject.empty())
        m_imgui->text(format_wxstr(_L("The service took the object to be: %1%"), from_u8(m_draft->subject)));
    // The count has a line of its own: it changes with every choice, and nothing below it may move when it does.
    m_imgui->text(format_wxstr(_L("%1% of %2% faces get a filament."), m_assigned, m_draft->seg.face_segment.size()));
    ImGui::PopTextWrapPos();

    struct Check
    {
        wxString title;  // short, with its count
        wxString detail; // the whole text, shown on pointing or in its popup
        bool     warn;
    };
    std::vector<Check> checks;
    if (!m_draft->not_done.empty()) {
        // What was asked for and not painted, as the service gave it: said plainly, not only in its note.
        wxString list;
        for (const std::string &item : m_draft->not_done)
            list += (list.empty() ? "" : "; ") + from_u8(item);
        // TRN %1% is a list of features with the reason each was not painted, as the AI service gave them.
        checks.push_back({format_wxstr(_L("Not painted (%1%)"), m_draft->not_done.size()), format_wxstr(_L("Not painted: %1%."), list), true});
    }
    if (!m_draft->far_colours.empty()) {
        // Named as the draft's list names colours: the service's note may say a colour the print will not have.
        wxString list;
        for (const auto &[asked, made] : m_draft->far_colours)
            // TRN %1% is the colour asked for, %2% the closest the loaded filaments make, each a name and "#RRGGBB".
            list += (list.empty() ? "" : ", ") + format_wxstr(_L("%1% (comes out %2%)"), from_u8(SP::color_name(asked) + " " + asked),
                                                               from_u8(SP::color_name(made) + " " + made));
        // TRN %1% is a list such as "light purple #C8A2E0 (comes out brown #8B6A2E)".
        checks.push_back({format_wxstr(_L("Colors not reached (%1%)"), m_draft->far_colours.size()),
                          format_wxstr(_L_PLURAL("No loaded filament or mix of them comes near %1%. Load a filament close to it for a true match.",
                                                 "No loaded filament or mix of them comes near these colors: %1%. Load filaments close to them for a true match.",
                                                 m_draft->far_colours.size()),
                                       list),
                          true});
    }
    if (const size_t unsure = size_t(std::count(m_draft->unsure.begin(), m_draft->unsure.end(), 1)); unsure > 0)
        checks.push_back({format_wxstr(_L("Unsure (%1%)"), unsure),
                          format_wxstr(_L_PLURAL("The service was unsure about %1% part. It is marked with a question mark: look at it first.",
                                                 "The service was unsure about %1% parts. They are marked with a question mark: look at them first.", unsure),
                                       unsure),
                          true});
    if (!m_draft->mixes.empty())
        checks.push_back({format_wxstr(_L("New mixes (%1%)"), m_draft->mixes.size()),
                          format_wxstr(_L_PLURAL("%1% new mixed filament is proposed for a color no loaded filament has. It is added to the project "
                                                 "only when you apply, and only if a part still uses it.",
                                                 "%1% new mixed filaments are proposed for colors no loaded filament has. They are added to the "
                                                 "project only when you apply, and only if a part still uses them.", m_draft->mixes.size()),
                                       m_draft->mixes.size()),
                          false});
    if (const size_t spots = segments.size() - std::min(m_draft->first_spot, segments.size()); spots > 0)
        checks.push_back({format_wxstr(_L("Marked features (%1%)"), spots),
                          format_wxstr(_L_PLURAL("The service marked %1% feature in the pictures that is no part of its own (the row with a star). It is filled "
                                                 "from where the service pointed, up to the model's own edges, or as a round patch where there are none: "
                                                 "adjust it with the painting tools after applying.",
                                                 "The service marked %1% features in the pictures that are no parts of their own (the rows with a star). Each "
                                                 "is filled from where the service pointed, up to the model's own edges, or as a round patch where there are "
                                                 "none: adjust them with the painting tools after applying.", spots), spots),
                          false});
    // What of the answer was not used, so that nothing asked for goes missing without a word.
    if (m_draft->not_placed > 0)
        checks.push_back({format_wxstr(_L("Marks left out (%1%)"), m_draft->not_placed),
                          format_wxstr(_L_PLURAL("%1% mark of the service lies on nothing in its picture and was left out.",
                                                 "%1% marks of the service lie on nothing in their pictures and were left out.", m_draft->not_placed),
                                       m_draft->not_placed),
                          true});
    if (m_draft->left_out > 0)
        checks.push_back({_L("Close-up surface left out"),
                          _L("The service gave a filament to the surface around a feature in a close-up. It was not taken, because it "
                             "would end in a ragged line where the close-up stops. That surface has the color of its part in the list."),
                          true});
    if (m_draft->not_kept)
        // TRN %1% is the app's own folder for kept answers; the answer could not be written there.
        checks.push_back({_L("Answer not kept"),
                          format_wxstr(_L("This answer could not be kept in %1%, so asking the same question again may give a different one."), from_u8(answers_dir())),
                          true});
    if (!m_draft->rules_note.empty())
        checks.push_back({_L("Color rules"), from_u8(m_draft->rules_note), true});
    if (!m_draft->notes.empty())
        checks.push_back({_L("The service's note"), from_u8(m_draft->notes), false});
    checks.push_back({_L("About this draft"),
                      _L("A draft: nothing changes until you apply. Turn the view to see every side; click a part to find it in the list.") +
                          (m_draft->used_stored ? "\n\n" + _L("Made from the answer given before to the same question, so it is the same as last time.") : wxString()),
                      false});

    // The chips: they wrap to a second line when the panel is narrow; pointing shows the text, a click keeps it open.
    {
        const float  right = ImGui::GetWindowContentRegionMin().x + wrap;
        const ImVec4 info{0.62f, 0.66f, 0.70f, 1.f};
        for (size_t c = 0; c < checks.size(); ++c) {
            const std::string title = into_u8(checks[c].title);
            const float       w     = ImGui::CalcTextSize(title.c_str()).x + 2.f * ImGui::GetStyle().FramePadding.x;
            if (c > 0) {
                ImGui::SameLine();
                if (ImGui::GetCursorPosX() + w > right)
                    ImGui::NewLine();
            }
            ImGui::PushID(("chip:" + title).c_str()); // an open popup belongs to its chip, not to a place in the row
            ImGui::PushStyleColor(ImGuiCol_Text, checks[c].warn ? k_warning : info);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.f, 0.f, 0.f, 0.f));
            ImGui::PushStyleColor(ImGuiCol_Border, checks[c].warn ? k_warning : info);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5f);
            if (ImGui::Button(title.c_str()))
                ImGui::OpenPopup("##check");
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(3);
            if (ImGui::IsItemHovered() && !ImGui::IsPopupOpen("##check"))
                m_imgui->tooltip(checks[c].detail, wrap);
            if (ImGui::BeginPopup("##check")) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
                if (checks[c].warn)
                    m_imgui->text_colored(k_warning, checks[c].detail);
                else
                    m_imgui->text(checks[c].detail);
                ImGui::PopTextWrapPos();
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
    }

    // The numbers in the list are the numbers in the pictures that were sent. The options share a row where they fit.
    if (m_imgui->bbl_checkbox(_L("Show the numbered pictures"), m_show_views))
        m_settle = 3;
    const auto same_row = [&wrap](const wxString &next) {
        ImGui::SameLine(0.f, ImGui::GetStyle().ItemSpacing.x * 3.f);
        const float w = ImGui::CalcTextSize(into_u8(next).c_str()).x + ImGui::GetFrameHeight() * 2.f;
        if (ImGui::GetCursorPosX() + w > ImGui::GetWindowContentRegionMin().x + wrap)
            ImGui::NewLine();
    };
    same_row(_L("Compare with original"));
    if (m_imgui->bbl_checkbox(_L("Compare with original"), m_show_original))
        changed = true;
    same_row(_L("Boundary cleanup"));
    if (m_imgui->bbl_checkbox(_L("Boundary cleanup"), m_tidy))
        changed = true;
    if (ImGui::IsItemHovered())
        m_imgui->tooltip(m_tidy ? format_wxstr(_L_PLURAL("%1% face adjusted (stray single triangles taken back).",
                                                         "%1% faces adjusted (stray single triangles taken back).", m_tidied), m_tidied) :
                                  _L("Off."),
                         wrap);
    if (m_show_views)
        render_views(wrap);

    if (m_imgui->button(_L("Keep all as it is"))) {
        std::fill(m_choice.begin(), m_choice.end(), 0);
        changed = true;
    }
    ImGui::SameLine();
    if (m_imgui->button(_L("Back to the suggestion"))) {
        m_choice = m_draft->suggested;
        changed  = true;
    }

    // One row per part: its number as in the pictures, its share of the surface, and the filament it gets.
    const std::vector<ColorRGBA> extruders = wxGetApp().plater()->get_extruders_colors();
    const auto                   slot_name = [this](int slot) {
        if (slot < 0 && size_t(-1 - slot) < m_draft->mixes.size()) {
            // TRN A proposed mixed filament: %1% is its recipe, e.g. "1 + 3 (70/30)", %2% the name of its colour.
            const GLGizmoAiPaint::Draft::Mix &mix = m_draft->mixes[size_t(-1 - slot)];
            std::string recipe, ratios;
            for (size_t k = 0; k < mix.components.size(); ++k) {
                recipe += (k ? "+" : "") + std::to_string(mix.components[k]);
                ratios += (k ? "/" : "") + std::to_string(mix.ratios[k]);
            }
            return into_u8(format_wxstr(_L("Mix %1% %2% %3%"), from_u8(recipe), from_u8(ratios), from_u8(SP::color_name(mix.color_hex))));
        }
        if (slot <= 0)
            return _u8L("Keep as it is");
        for (const SP::FilamentInfo &f : m_draft->filaments)
            if (f.index == slot)
                return std::to_string(slot) + "  " + SP::color_name(f.color_hex) + (f.type.empty() ? std::string() : "  " + f.type);
        return std::to_string(slot);
    };
    // The list takes the room left above the buttons, so the panel itself never scrolls; it scrolls inside instead.
    const float row       = ImGui::GetFrameHeightWithSpacing();
    const float room_left = m_panel_room - ImGui::GetCursorPosY() - row - 2.f * ImGui::GetStyle().WindowPadding.y - 4.f;
    const float list_h    = std::max(row * 3.f, std::min(room_left, row * float(segments.size()) + 4.f));
    ImGui::BeginChild("##parts", ImVec2(wrap, list_h), true);
    for (size_t i = 0; i < segments.size(); ++i) {
        ImGui::PushID(int(i));
        const bool selected = int(i) == m_selected;
        if (selected && m_scroll_to_selected) {
            ImGui::SetScrollHereY(0.5f);
            m_scroll_to_selected = false;
        }
        ImGui::AlignTextToFramePadding();
        // The part's number as in the pictures and the name the service gave it; without a name, its share of the surface.
        const std::string share  = (boost::format("%.1f%%") % (segments[i].area_fraction * 100.)).str();
        const std::string name   = i < m_draft->names.size() ? m_draft->names[i] : std::string();
        const bool        unsure = i < m_draft->unsure.size() && m_draft->unsure[i] != 0;
        // A marked feature has no number in the pictures: its row begins with a star.
        const std::string label  = i >= m_draft->first_spot ? "*  " + (name.empty() ? share : name) :
                                   "#" + std::to_string(segments[i].id) + (unsure ? " ?  " : "  ") + (name.empty() ? share : name);
        // A long name ends where its column ends and does not run under the colour and the list; pointing at it shows all of it.
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::PushClipRect(at, ImVec2(ImGui::GetWindowPos().x + wrap * 0.46f - ImGui::GetStyle().ItemSpacing.x, at.y + ImGui::GetFrameHeight()), true);
        if (selected)
            ImGui::TextColored(ImVec4(k_highlight.r(), k_highlight.g(), k_highlight.b(), 1.f), "%s", label.c_str());
        else if (unsure)
            ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.1f, 1.f), "%s", label.c_str());
        else
            ImGui::TextUnformatted(label.c_str());
        ImGui::PopClipRect();
        if (ImGui::IsItemHovered() && !name.empty())
            m_imgui->tooltip(from_u8(name + "  " + share), wrap);
        ImGui::SameLine(wrap * 0.46f); // the columns follow the panel, which is narrower on a small screen
        const int   slot = m_choice[i];
        ImVec4 swatch = slot > 0 && size_t(slot) <= extruders.size() ?
            ImVec4(extruders[size_t(slot - 1)].r(), extruders[size_t(slot - 1)].g(), extruders[size_t(slot - 1)].b(), 1.f) : ImVec4(0.5f, 0.5f, 0.5f, 0.35f);
        if (slot < 0 && size_t(-1 - slot) < m_draft->mixes.size()) {
            ColorRGBA c;
            if (decode_color(m_draft->mixes[size_t(-1 - slot)].color_hex, c))
                swatch = ImVec4(c.r(), c.g(), c.b(), 1.f);
        }
        ImGui::ColorButton("##swatch", swatch, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoDragDrop,
                           ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(wrap * 0.46f - ImGui::GetFrameHeight() - 2.f * ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::BeginCombo("##filament", slot_name(slot).c_str())) {
            const int options = int(m_draft->filaments.size() + m_draft->mixes.size());
            for (int option = 0; option <= options; ++option) {
                const int value = option == 0 ? 0 :
                                  option <= int(m_draft->filaments.size()) ? m_draft->filaments[size_t(option - 1)].index :
                                                                             -1 - (option - 1 - int(m_draft->filaments.size()));
                if (ImGui::Selectable(slot_name(value).c_str(), value == slot)) {
                    m_choice[i] = value;
                    m_selected  = int(i);
                    changed     = true;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGuiWrapper::push_confirm_button_style();
    if (m_imgui->button(_L("Apply as paint")))
        m_action = Action::Apply;
    ImGuiWrapper::pop_confirm_button_style();
    ImGui::SameLine();
    ImGuiWrapper::push_cancel_button_style();
    if (m_imgui->button(_L("Discard")))
        m_action = Action::Close;
    ImGuiWrapper::pop_cancel_button_style();

    if (changed) {
        m_dirty = true;
        m_parent.set_as_dirty();
    }
}

} // namespace GUI
} // namespace Slic3r
