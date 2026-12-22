// Semantic auto-paint: split a single-colour mesh into surface segments, describe them (as data and as
// rendered views) to a vision-language model, and turn the model's segment -> filament answer into
// ordinary multi-material paint. Everything here is deterministic and independent of the network and the
// GUI; the provider round trip lives in slic3r/Utils/SemanticPaintClient.
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Point.hpp"
#include "BoundingBox.hpp"
#include "TriangleMesh.hpp"

namespace Slic3r { namespace SemanticPaint {

struct SegmentParams
{
    // Parts end at folds of the surface: an inward fold sharper than fold_deg (a collar on a cardigan, a hem, the line
    // between hair and face), or an outward one sharper than edge_deg (the edge of a box). Smooth or gently rounded
    // surface is crossed, whichever way it faces.
    double fold_deg = 20.0;
    double edge_deg = 75.0;
    // A mesh of more triangles than this is judged on a simplified copy of about this many and the parts carried back
    // to it: from one triangle to the next a dense mesh (a million triangles from a generator) bends by a fraction of
    // a degree even at a hem, and at this scale a hem is a fold again.
    size_t judge_faces = 20000;
    // Segments smaller than this fraction of the surface are merged into their longest-bordering neighbour.
    double min_area_fraction = 0.004;
    // At most this many segments are made by merging (the smallest are merged first). Floating shells that touch
    // nothing cannot be merged: beyond this budget the small ones take the part nearest them, but a shell of at least
    // min_area_fraction keeps a part of its own, so a model of many such shells (a flexi figure's links) has more.
    size_t max_segments = 32;
};

struct Segment
{
    int      id{0};
    size_t   faces{0};
    double   area{0.};
    double   area_fraction{0.};
    // Centroid and extent in [0,1] relative to the mesh bounding box.
    Vec3d    centroid{0., 0., 0.};
    Vec3d    bbox_min{0., 0., 0.};
    Vec3d    bbox_max{0., 0., 0.};
    // Area-weighted mean normal (unit).
    Vec3d    normal{0., 0., 1.};
};

struct Segmentation
{
    std::vector<int>     face_segment; // per face, index into `segments`
    std::vector<Segment> segments;
    BoundingBoxf3        bbox;
};

Segmentation segment_mesh(const indexed_triangle_set &its, const SegmentParams &params = {});

struct Image
{
    int                        width{0};
    int                        height{0};
    std::vector<unsigned char> rgb; // width * height * 3
};

struct View
{
    std::string name;
    Vec3d       view_dir; // direction the camera looks along
    Vec3d       up;
};

// Front, back, left, right, top, an isometric view and one from underneath: together they show the whole model, so a
// belly that faces the bed or the wheels of a car lying on its side can be seen and coloured.
std::vector<View> default_views();

// Renders a flat-shaded orthographic view: each segment in its own tint, a dark line where two segments meet, and
// the segment's number in a white badge on it. A badge is left out where the segment shows too little in this view
// or its badge would cover another one; `labelled`, when given, receives the numbers that were drawn, in order.
Image render_view(const indexed_triangle_set &its, const Segmentation &seg, const View &view, int size = 768, std::vector<int> *labelled = nullptr);

// The colour one face is drawn in.
using FaceColor = std::array<unsigned char, 3>;

// The views a painted draft is shown in: the same as the question's.
std::vector<View> draft_views();

// The same flat-shaded view as render_view, each face in the colour given and no numbers: how a proposal would look.
Image render_draft(const indexed_triangle_set &its, const View &view, const std::vector<FaceColor> &face_colors, int size = 384);

// PNG bytes of an image (empty on failure).
std::string encode_png(const Image &image);

std::string base64_encode(const std::string &bytes);

struct FilamentInfo
{
    int         index{1}; // 1-based slot
    std::string type;
    std::string color_hex; // "#RRGGBB"
    std::string name;
    std::string mixed_of;  // for a mixed filament: its physical slots, e.g. "1 and 3"; empty for a physical one
    std::string preset;    // the filament preset's name, for the project's color rules; never put in the question
};

// The colour of every face for a per-face filament list (0 = kept as it is, drawn in a neutral grey): each
// filament's own colour. A filament without a readable colour is drawn in the same grey.
std::vector<FaceColor> draft_face_colors(const std::vector<int> &face_filament, const std::vector<FilamentInfo> &filaments);

// Plain-English name of a colour ("dark red", "light blue", ...).
std::string color_name(const std::string &hex);

// Text of the question put to the model. `labelled_per_view`, when it has one entry per view, tells the model which
// numbers each picture carries, so that a number it cannot find is known to be missing and is not guessed.
// `base_filament` is the slot the object is printed in where it is not painted (0 = not said): what a segment left
// at 0 will look like, which the model otherwise has to guess.
std::string build_prompt(const Segmentation &seg, const std::vector<FilamentInfo> &filaments, const std::string &object_name,
                         const std::vector<std::string> &view_names, const std::string &user_hint = {},
                         const std::vector<std::vector<int>> &labelled_per_view = {}, int view_size = 768, int base_filament = 0);

// Command provider: any program that reads the prompt on stdin and prints the answer on stdout (Claude Code's
// `claude -p`, `ollama run`, `llm`, a script...). Command-line tools cannot take inline images, so the views are
// written to files and the prompt lists their paths. Without pictures the prompt goes as it is.
std::string command_prompt(const std::string &prompt, const std::vector<std::string> &image_paths);
// Answer text from a command's stdout: unwraps `{"result": "..."}` (Claude Code's --output-format json) and
// otherwise returns the output unchanged. Empty when the command reported an error.
std::string command_reply_text(const std::string &stdout_text);

// OpenAI-compatible chat completions (OpenAI, Ollama /v1, LM Studio, vLLM, OpenRouter...). `png_b64` holds the
// base64 PNGs in view order and is sent as data-URL images.
std::string openai_request_json(const std::string &model, const std::string &prompt, const std::vector<std::string> &png_b64);
std::string openai_reply_text(const std::string &body);

// seg_to_filament[i] is the 1-based filament slot for segment i, or 0 for "leave unpainted". Segments the reply
// does not mention, or maps outside 1..filament_count, stay 0. std::nullopt when no assignment could be read.
std::optional<std::vector<int>> parse_assignments(const std::string &reply_text, size_t segment_count, size_t filament_count);

// What the model answered, per segment: the filament (0 = leave as it is), the name it gave the part ("left ear"),
// and whether it said it was unsure. `object` is what it took the model to be.
// A feature the user asked for that is no segment of its own (an eye, a nose): where the model saw it in one view,
// as a circle in that view's pixels, and the filament it should get.
struct Spot
{
    std::string name;
    int         view{-1}; // index into the views, in the order they were sent
    double      x{0.}, y{0.}, r{0.};
    int         filament{0};
    // With filament 0: the colour the feature should have ("#RRGGBB") when no listed filament is close to it (a lip or
    // an eye colour); NIA offers a mix of the loaded filaments for it, as for a part. Empty otherwise.
    std::string color;
    // A mark placed in a close-up already knows where it lands: on the surface at `at`, `at_radius` across (model
    // units); `view`, x, y and r are then not used.
    bool        placed{false};
    Vec3d       at{Vec3d::Zero()};
    double      at_radius{0.};
};
struct Suggestion
{
    std::vector<int>         filament;
    std::vector<std::string> name;
    std::vector<char>        unsure;
    // Per segment: the colour the part should have ("#RRGGBB") when the model found no listed filament close to it and
    // gave filament 0; empty otherwise. NIA offers a mix of the loaded filaments for it, made with the slicer's mixer.
    std::vector<std::string> color;
    std::string              object;
    std::vector<Spot>        spots; // in the order given: a later one is painted over an earlier one
    // A circle round each face in a view that shows it (no filament): each face gets a close-up of its own, which takes
    // in the spots that lie on it.
    std::vector<Spot>        faces;
    std::string              notes; // what the model had to say, e.g. what of the request it could not do
};
// Reads an answer in the shape build_prompt asks for ("parts"), or in the earlier one ("assignments"). Names are cut
// to a short length and stripped of control characters: they are shown to the user. std::nullopt when neither is found.
// Spots are read only when `view_names` is given: a spot names its view by that name ("front"), by its file name
// ("view1.png") or by its number from 1.
std::optional<Suggestion> parse_suggestion(const std::string &reply_text, size_t segment_count, size_t filament_count,
                                           const std::vector<std::string> &view_names = {});

// A marked feature as it is painted. It is filled from the face at its middle the way the slicer's fill tool does:
// across neighbouring faces for as long as the surface bends by no more than k_spot_fill_angle from one to the
// next, so the fill stops at the model's own edges (the rim of an eye). The fill never leaves a ball around the
// middle. Where the model has edges that hold the fill back, the feature is the filled faces and the ball is larger
// than the mark, to let the fill reach those edges; where it has none, the feature is the ball itself, as large as
// the mark, and its outline is round whatever the triangles are.
struct SpotPatch
{
    int              segment{-1};  // the part made for the feature, an index into Segmentation::segments
    Vec3f            center{Vec3f::Zero()}; // of the ball: on the surface for one mark, inside the model for marks from several views
    float            radius{0.f};  // of the ball
    int              seed_face{-1}; // a face inside the ball, where the painting starts
    std::vector<int> faces;    // the feature's faces
    std::vector<int> excluded; // faces inside the ball that the fill did not reach, when edges held it back; else empty
    bool             by_faces{false}; // painted as its faces, whole: its outline is the model's own edges. Else as the ball.
};
constexpr double k_spot_fill_angle = 30.; // degrees; the fill tool's own default

// Makes a part of its own for every feature marked in the suggestion. A mark is taken to the surface point under
// its middle in its view; marks of one filament that land close together are one place (the same nose seen from the
// front and from above, whatever it was called in each) and give one patch there; marks of one name far apart (two
// eyes) give several patches of one part. The new parts come after the existing ones, which lose the faces inside the balls; they
// get the mark's filament and name. Returned in the order they are to be painted: a later one goes over an earlier
// one. A mark that lies on no surface gives nothing.
// `skip`, when given, has one entry per spot: those marked are left out (a close-up has taken their place).
// `not_placed`, when given, receives how many of the other marks lay on no surface.
std::vector<SpotPatch> apply_spots(const indexed_triangle_set &its, Segmentation &seg, Suggestion &suggestion, const std::vector<View> &views,
                                   int size = 768, const std::vector<char> *skip = nullptr, int *not_placed = nullptr);

// A close look at one marked place, for a second question. In the whole-model views a small feature (an eye) is a
// few dozen pixels wide, and the model cannot see what it is made of. Around the place the surface is split into
// pieces along the model's own edges, the way the fill tool splits it, and along the grooves of its relief (a
// generated model's eyes, lids and lips meet the face in shallow grooves, not edges; a deep sunk line is a piece of
// its own); a close-up shows them numbered from 1, so that each can be given a filament and its outline is the model's own.
struct CloseUp
{
    std::string                   name;   // what the marks at the place were called
    bool                          face{false}; // a whole face, marked as one (see spots_replaced() for how its marks give way)
    std::vector<int>              spots;  // the suggestion's spots at the place
    View                          view;   // looking straight at the place
    Vec3d                         center{Vec3d::Zero()};
    double                        half{1.}; // the close-up shows this far to each side of `center`
    std::vector<std::vector<int>> pieces;   // each piece's faces; piece number = index + 1
    // The piece that is the surface around the feature (index into `pieces`), or -1: one piece that is most of what was
    // looked at and goes on past its edge. It is shown and numbered, and an answer's filament for it is not taken:
    // painted, it would end in the ragged line where the looking stopped.
    int                           around{-1};
    // For each of `spots`, and each piece: the share of the surface the mark covers that lies in that piece. A mark
    // gives way to the close-up's answer only where the pieces that got a filament hold a fair share of it; a nose
    // on a smooth snout, with only a strip of the mouth's edge under it, stays the round patch it was.
    std::vector<std::vector<float>> cover;
    // For each of `spots`, and each piece: whether the piece reaches within twice the mark's size of its middle. A
    // face's mark misplaced beside its feature gives way to a piece of its colour only there (see spots_replaced()).
    std::vector<std::vector<char>> nearby;
    // Per piece, filled by render_closeup: where it shows in the numbered picture, its share of the numbered surface,
    // and whether it is a ring or arc (its middle is not on it), for the question; empty for a piece not shown.
    std::vector<std::string>        looks;
};
// The marked places that have pieces of their own: at least three (two of the feature and what lies around it).
// A place with none, such as a nose on a smooth snout, gets no close-up and stays a round patch. At most six.
// `seg`, when given, is the split the first question was asked with: a piece never crosses from one of its parts into
// another (hair and face that are parts of their own stay apart in a face's close-up).
std::vector<CloseUp> find_closeups(const indexed_triangle_set &its, const Suggestion &suggestion, const std::vector<View> &views, int size = 768,
                                   const Segmentation *seg = nullptr);

// A close-up's two pictures: the bare shape, and the same with the pieces tinted and numbered. `labelled` receives
// the numbers the second picture carries.
// `looks`, when given, receives CloseUp::looks for it: a piece's number on a thin ring can be read as the piece beside
// it, so the question also says where each piece is and how it is shaped.
std::pair<Image, Image> render_closeup(const indexed_triangle_set &its, const CloseUp &closeup, int size = 768, std::vector<int> *labelled = nullptr,
                                       std::vector<std::string> *looks = nullptr);

// The second question: what each numbered piece of each close-up is, and its filament. Pictures go two per close-up, in order.
// `first`, when given, is the first answer: what it gave each part is repeated, so that the close-ups' answer agrees with it.
std::string build_closeup_prompt(const std::vector<CloseUp> &closeups, const std::vector<std::vector<int>> &labelled_per_closeup,
                                 const std::vector<FilamentInfo> &filaments, const std::string &object, const std::string &user_hint = {},
                                 const Suggestion *first = nullptr, int closeup_picture_size = 768);

struct PieceChoice
{
    std::string name;
    int         filament{0}; // 0 = leave as the surface around it is
    std::string color;       // with filament 0: a colour no filament has ("#RRGGBB"), for which a mix is offered
    bool        given() const { return filament > 0 || !color.empty(); }
};
struct CloseUpAnswer
{
    std::vector<std::vector<PieceChoice>> pieces; // per close-up, per piece (index = number - 1)
    // Per close-up: the names of the first answer's marks on it that the answer says not to paint (see spots_replaced).
    std::vector<std::set<std::string>>    dropped;
    // Per close-up: features the answer marked itself in the close-up's numbered picture, because no piece is them
    // (lips that are no shape of their own): x, y and r in that picture's pixels. See place_closeup_marks.
    std::vector<std::vector<Spot>>        added;
    // What the answer says it could not paint, and why ("blue eyes: sculpted closed"), to be shown plainly.
    std::vector<std::string>              not_done;
    std::string                           notes;
    int                                   left_out{0}; // filaments the answer gave to an `around` piece, which were not taken
};
// std::nullopt when the answer has no "closeups" list. Pieces it does not mention, or gives a filament that does not exist, stay 0,
// and so does a close-up's `around` piece whatever the answer gives it.
std::optional<CloseUpAnswer> parse_closeups(const std::string &reply_text, const std::vector<CloseUp> &closeups, size_t filament_count);

// Which spots a close-up's answer replaces (1) and which stay (0): those of which the pieces that got a filament hold at
// least three tenths (see CloseUp::cover). A close-up without `cover` replaces all its spots once any piece got a filament.
// A mark the close-up's answer dropped by name gives way whatever its pieces got: seen close, the service may find that
// the feature should not be painted (eyes sculpted closed) or is a piece it coloured itself.
// With `spots` (the suggestion's), a face's mark also gives way when a piece of its close-up near it got the mark's
// colour; with `filaments`, a filament slot is compared by its colour, so a slot and a colour asked for can match.
std::vector<char> spots_replaced(size_t spot_count, const std::vector<CloseUp> &closeups, const CloseUpAnswer &answer,
                                 const std::vector<Spot> *spots = nullptr, const std::vector<FilamentInfo> *filaments = nullptr);

// The whole close-up answer, in order: the first answer's marks that stay (spots_replaced), then the close-ups' pieces
// (apply_closeups), then the marks the close-up placed itself (place_closeup_marks), last because they sit on pieces
// (an iris on the white of an eye). Returns every patch made; `not_placed` counts marks that lay on nothing.
std::vector<SpotPatch> apply_closeup_answer(const indexed_triangle_set &its, Segmentation &seg, Suggestion &suggestion, const std::vector<CloseUp> &closeups,
                                            const CloseUpAnswer &answer, const std::vector<View> &views, int size,
                                            const std::vector<FilamentInfo> *filaments = nullptr, int *not_placed = nullptr);

// Adds to `suggestion.spots` the marks the close-up answer placed itself (CloseUpAnswer::added), each found on the
// surface under its middle in the close-up's picture (as render_closeup draws it at `size`) and sized from it: a
// patch where the feature really is, at the close-up's detail, instead of a circle sized in a picture of the whole
// model. Returns how many could not be placed (beside the model). To be called before apply_spots().
int place_closeup_marks(const indexed_triangle_set &its, Suggestion &suggestion, const std::vector<CloseUp> &closeups, const CloseUpAnswer &answer,
                        int size = 768);

// Makes a part of its own for every piece that got a filament, after the existing ones, with the piece's name. To be
// called after apply_spots() with spots_replaced() as its `skip`. The patches are painted by their faces.
std::vector<SpotPatch> apply_closeups(const indexed_triangle_set &its, Segmentation &seg, Suggestion &suggestion, const std::vector<CloseUp> &closeups,
                                      const CloseUpAnswer &answer);

// Which segments carry a number in no view at all (1) and which in at least one (0): the first cannot be seen by
// the model, so they are not asked about.
std::vector<char> unseen_segments(size_t segment_count, const std::vector<std::vector<int>> &labelled_per_view);

// Gives every segment marked in `follows` the filament of the neighbouring segment it shares the longest border
// with, among those that are not followers themselves or were settled before it, and with `color` given, the colour
// asked for too (a part to be mixed is filament 0 and a colour). A follower that borders no such segment (a separate
// shell, such as a link of a flexi figure) takes those of the nearest one; with none at all it keeps what it had. The
// other segments are returned unchanged.
std::vector<int> follow_neighbours(const indexed_triangle_set &its, const Segmentation &seg, std::vector<int> seg_to_filament,
                                   const std::vector<char> &follows, std::vector<std::string> *color = nullptr);

// Per-face painted filament (0 = unpainted) for a segment -> filament map.
std::vector<int> face_filaments(const Segmentation &seg, const std::vector<int> &seg_to_filament);

// One conservative pass over the colour boundaries of a per-face filament list (0 = left as it is). A face is given
// its neighbours' filament only when two of its three neighbours agree on another filament and the boundary gets
// shorter by it; that takes back a single triangle poking into another colour. Never changed: faces at 0, faces
// next to a 0 or to an open or non-manifold edge, faces across a crease (normals more than about 20 degrees apart),
// and connected patches of one filament of eight faces or fewer, which are taken as intended detail. Neighbours are
// found by vertex position, so a mesh with repeated vertices gives the same answer. The input is not changed.
std::vector<int> clean_paint_boundaries(const indexed_triangle_set &its, const std::vector<int> &face_filament);

// The same question gets the same answer. A service's answers vary from one asking to the next (the same model, hint
// and filaments gave a white cat one time and a red one the next), so an answer that was understood is kept under the
// question it answered, and asking the same question again uses it. The key is a SHA-256 over `who` (the provider,
// its command, model and server: never a key's value) and the exact question, its text and every picture's bytes; a
// different model, hint, filament set or service is a different question. Empty when the hash cannot be made.
std::string question_key(const std::string &who, const std::string &prompt, const std::vector<std::string> &images);
// The answer kept in `dir` for `key`; nothing when there is none or it cannot be read.
std::optional<std::string> stored_answer(const std::string &dir, const std::string &key);
// Keeps `answer` in `dir` (made when missing) under `key`, replacing an earlier one; written whole or not at all.
bool store_answer(const std::string &dir, const std::string &key, const std::string &answer);

}} // namespace Slic3r::SemanticPaint
