#!/usr/bin/env python3
"""Audit first-party code for hand-written copies of a consolidated primitive.

A primitive that exists once in `core` but is re-implemented at a call
site stops being one primitive: the copies drift, and the drift is silent
because a hash with the wrong seed, or a slot table with a different wrap
rule, still appears to work. The FNV-1a seed was already mistyped in two
copies (a digit dropped from the 64-bit offset) without anything noticing.

Each consolidation adds one rule here, so the merge it performed cannot be
undone by the next call site that needs the same thing. Rules name the
canonical owner and the evidence of a copy — usually a magic constant,
since a copied algorithm carries the original's numbers.

Scope is non-test first-party code for the production primitives. A test
may legitimately want the arithmetic without the contract
(`scheduler_stress` uses these multipliers as CPU work, not as a hash),
and migrating the test tree is tracked separately on #484. Python copies
are out of reach of a C++ primitive and are tracked there too. The test
tree has primitives of its own -- test doubles every suite used to copy --
and TEST_RULES holds those, checked under `tests` only. SHADER_RULES holds
the engine shaders' primitives, each a header the others include.

Usage:
  python tools/check_duplicate_primitives.py            # report, exit 1 on findings
  python tools/check_duplicate_primitives.py --root DIR # audit an alternate tree
"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys

from source_roots import ENGINE_SOURCE_ROOTS

CPP_SUFFIXES = {".cpp", ".cc", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl"}
# A shader stage and a shader header. The second is a shell script anywhere
# but in the engine's shader folder, so only that folder is scanned for it.
SHADER_SUFFIXES = {".sc", ".sh"}
SHADER_ROOTS = ("engine_assets/shaders",)

# First-party roots holding production and tool code. `tests` is excluded;
# see the module docstring.
AUDITED_ROOTS = ENGINE_SOURCE_ROOTS + ("tools",)


class Rule:
    """One consolidated primitive and the evidence that it was copied."""

    def __init__(self, name: str, owner: str, pattern: str, remedy: str,
                 allowed: tuple[str, ...] = ()) -> None:
        self.name = name
        self.owner = owner
        self.pattern = re.compile(pattern)
        self.remedy = remedy
        # Files that match the pattern for a different primitive, each
        # named with the reason beside the rule.
        self.allowed = allowed


RULES: tuple[Rule, ...] = (
    Rule(
        name="strict float-token parsing",
        owner="core/src/text_parse.cpp",
        # Parsing a whole token as a finite float is what a cvar value, a
        # stored preference and a console argument share; the cvar and
        # the preference reader each carried a copy, and the console
        # parsed with atof, which turned a typo into 0. The JSON reader
        # parses its own number grammar and the fog-colour reader scans a
        # list with a cursor, so both may call strtof themselves.
        pattern=r"\bstd::(?:strtof|strtod|atof)\s*\(",
        remedy="include engine/core/text_parse.h and use parse_float_token",
        allowed=("core/src/json.cpp", "renderer/src/render_settings.cpp"),
    ),
    Rule(
        name="FNV-1a hashing",
        owner="core/include/engine/core/hash.h",
        # The 32- and 64-bit offsets and primes, plus the truncated offset
        # that copy-paste has already produced in this tree. The bounds are
        # digit-only lookarounds, not \b: a literal carries a ULL suffix, so
        # a trailing \b never matches (digit and 'U' are both word
        # characters) and the rule would pass over every real copy.
        pattern=r"(?<![0-9])(14695981039346656037|1099511628211|2166136261"
        r"|16777619|1469598103934665603)(?![0-9])",
        remedy="include engine/core/hash.h and use fnv1a_32/fnv1a_64 or "
        "their _append forms",
    ),
    Rule(
        name="the draw sort key's bit layout",
        owner="renderer/include/engine/renderer/command_buffer_builder.h",
        # The shifts that place the key's fields. Render prep, the sort and
        # the flush each carried their own copy of these, so a field could
        # move in one and not the others and draws would silently sort
        # wrong. A copy is always a shift by one of the field offsets
        # applied to a 64-bit literal, which is what this matches.
        pattern=r"1ULL\s*<<\s*63U|<<\s*(?:56U|36U)(?![0-9])",
        remedy="include engine/renderer/command_buffer_builder.h and use "
        "the kDrawKey* constants or the draw_key_* accessors",
    ),
    Rule(
        name="the per-draw forward uniform upload",
        owner="renderer/src/command_buffer_flush_uniforms.cpp",
        # Writing one of the per-draw material or transform locations is
        # what a copied forward draw loop looks like. The forward pass,
        # the deferred path's transparent pass and each scene capture
        # each carried one, so a uniform added to one draw could be
        # forgotten in the other two and the same material shaded
        # differently depending on which pass drew it. Per-frame
        # uniforms (time, camera, lighting, fog) legitimately stay in
        # the passes and are deliberately not matched here.
        pattern=r"set_param_\w+\(\s*backend\.pbr(?:Albedo|Roughness|Metallic"
        r"|Opacity|Emissive|HasAlbedoTexture|Model|Mvp|NormalMatrix)Location",
        remedy="call upload_forward_material and draw_forward_command from "
        "command_buffer_flush_internal.h instead of uploading the set by hand",
    ),
    Rule(
        name="the engine's one asset catalog",
        owner="runtime/src/engine_pipeline.cpp",
        # Constructing a catalog is what a second one looks like: a
        # by-value member or variable, or AssetCatalog() behind a new. The
        # renderer once embedded its own, and every system that named an
        # asset reached it through the renderer. Pointers and references
        # to the one the pipeline owns are how everything else reaches it,
        # and are not matched; nor is the type's own declaration, its
        # defaulted constructor or its destructor.
        pattern=r"(?<!~)\bAssetCatalog\s*\(\s*\)(?!\s*noexcept\s*=)"
        r"|\bAssetCatalog\s+(?!final\b)[A-Za-z_]\w*\s*(?:\{|;|=)",
        remedy="take a content::AssetCatalog pointer from "
        "EngineAssetDatabaseService or as a parameter instead of holding one",
    ),
    Rule(
        name="frustum plane extraction",
        owner="math/include/engine/math/frustum.h",
        # A Gribb-Hartmann copy adds or subtracts a matrix's x, y or z row
        # to or from its w row: `c0.w + c0.x` on columns, `vp[3] + vp[0]`
        # on a float array. Render prep and light culling each carried
        # one, and only render prep's placed the near plane by the
        # device's depth convention.
        pattern=r"(\b\w+)\.w\s*[-+]\s*\1\.[xyz]\b"
        r"|(\b\w+)\[3\]\s*[-+]\s*\2\[[012]\]",
        remedy="include engine/math/frustum.h and use "
        "frustum_from_view_projection and the frustum_excludes_* tests",
    ),
    Rule(
        name="the perspective divide of an unprojection",
        owner="math/include/engine/math/frustum.h",
        # Dividing a homogeneous point's x, y or z by its own w, or taking
        # its w's reciprocal, is what a copied unproject looks like. The
        # shadow cascade fit and the editor camera each carried one, with
        # different degenerate-w thresholds and failure handling.
        pattern=r"(\b\w+)\.[xyz]\s*/=?\s*\1\.w\b"
        r"|\b1\.0F?\s*/\s*\w+\.w\b",
        remedy="include engine/math/frustum.h and use unproject_ndc or "
        "frustum_corners",
    ),
    Rule(
        name="the affine point and vector transforms",
        owner="math/include/engine/math/mat4.h",
        # Defining a Vec3-returning transform_point or transform_vector is
        # what a copy looks like: the contact clipper, the collider
        # geometry and the physics queries each defined their own.
        pattern=r"\bVec3\s+transform_(?:point|vector)\s*\(",
        remedy="include engine/math/mat4.h and use math::transform_point "
        "or math::transform_vector",
    ),
    Rule(
        name="the built-in primitive colliders",
        owner="runtime/src/primitive_collider.cpp",
        # Assigning a primitive's hull source, or writing the pyramid's
        # 0.58 half-depth, is what a copy looks like: the editor's Create
        # menu and Lua's spawn_shape each described the six primitives,
        # and only one of them kept the plane's top on its surface.
        pattern=r"=\s*(?:\w+::)*HullSource::(?:Cylinder|Pyramid)\b"
        r"|\bVec3\s*\(\s*0\.5F?\s*,\s*0\.5F?\s*,\s*0\.58F?\s*\)",
        remedy="include engine/runtime/primitive_collider.h and use "
        "runtime::primitive_collider",
    ),
    Rule(
        name="UI-scaled pixel sizes",
        owner="editor/src/editor_session.h",
        # A literal pixel size in a layout call is what an unscaled one
        # looks like: the toolbar, Console, Inspector and remove buttons
        # each laid out at fixed pixels, which stopped fitting as the
        # font grew with the UI scale. Zero and -1 are ImGui's "auto" and
        # "fill" values, not sizes; a literal inside editor_px or a string
        # is scaled or is text.
        pattern=r"\b(?:SetNextItemWidth|PushItemWidth|SameLine|SetCursorPos[XY]?"
        r"|Indent|Dummy|SetNextWindowSize)\s*\([^;]*?"
        r"(?<![-\w.\"])(?<!editor_px\()[1-9][0-9]*\.[0-9]*F?\b",
        remedy="wrap the size in editor_px, or derive it from the style or "
        "a text size",
    ),
    Rule(
        name="the theme's status text colours",
        owner="editor/src/editor_theme.h",
        # A literal colour handed to a text call, or kept in a named colour
        # constant, is what a copy looks like: fifteen panels each picked
        # their own red, amber or blue for problems and live state, and
        # none of them could follow the light theme. A literal on the line
        # after the call is not caught; review looks for that.
        pattern=r"\bTextColored\s*\(\s*ImVec4\s*\("
        r"|\bPushStyleColor\s*\(\s*ImGuiCol_Text\s*,\s*ImVec4\s*\("
        r"|\bImVec4\s+k\w*Colou?r\s*[({]",
        remedy="include editor_theme.h and use theme_tone_color, or a "
        "theme token through theme_color_vec4",
    ),
    Rule(
        name="the label padding that clears a row's symbol",
        owner="editor/src/editor_facet_controls.cpp",
        # One space measured alone is what a copy looks like: ImGui rounds
        # a text width up, so a narrow face's space reads a pixel wide and
        # the padding came up short, the label running into the symbol in
        # the section headers, the Entities rows and the Assets rows.
        pattern=r"CalcTextSize\(\s*\" \"\s*\)",
        remedy="include editor_facet_controls.h and use label_pad_spaces",
    ),
    Rule(
        name="the local calendar time",
        owner="core/src/local_time.cpp",
        # The platform's thread-safe conversion is what a copy looks like:
        # the log's timestamp and the editor's dated file names each
        # carried the localtime_s / localtime_r pair, and the Log panel's
        # line times were about to be a third.
        pattern=r"\blocaltime_[rs]\s*\(|\bstd::localtime\s*\(",
        remedy="include engine/core/local_time.h and use local_time",
    ),
    Rule(
        name="the lettered multi-component field",
        owner="editor/src/editor_inspector_widgets.cpp",
        # ImGui's own two-, three- and four-component fields and its colour
        # edit are what a copy looks like: they name no component, so a
        # value reads by position or colour alone, which tells a reader who
        # cannot tell red from green nothing and leaves which axis is depth
        # to a guess.
        pattern=(r"\bImGui::(?:(?:Drag|Input|Slider)(?:Float|Int)[234]"
                 r"|ColorEdit[34])\s*\("),
        remedy=("include editor_inspector_widgets.h and use "
                "inspector_drag_floats, inspector_input_floats or "
                "inspector_linear_color3"),
    ),
    Rule(
        name="the menu field",
        owner="editor/src/editor_facet_combos.cpp",
        # ImGui's own combo is what a copy looks like: it ends its frame in
        # a filled arrow block, so the Inspector's menus, the top bar's
        # speed and the import settings each read in a different hand from
        # the chevron Facet draws.
        pattern=r"\bImGui::(?:BeginCombo|Combo)\s*\(",
        remedy="include editor_facet_combos.h and use begin_combo or combo",
    ),
    Rule(
        name="the menu row",
        owner="editor/src/editor_facet_menus.cpp",
        # ImGui's own rows are what a copy looks like: a square-cornered
        # bar lights them, where every other row of the editor is rounded.
        pattern=r"\bImGui::(?:MenuItem|BeginMenu)(?:Ex)?\s*\(",
        remedy="include editor_facet_menus.h and use menu_item, check_item, "
        "begin_menu or begin_bar_menu",
    ),
    Rule(
        name="the tooltip",
        owner="editor/src/editor_facet_tooltip.cpp",
        # ImGui's own call is what a copy looks like: it writes a sentence
        # as one line, however wide that makes the tip.
        pattern=r"\bImGui::(?:SetTooltip|SetItemTooltip"
        r"|Begin(?:Item)?Tooltip(?:Ex)?)\s*\(",
        remedy="include editor_facet_tooltip.h and use show_item_tooltip, "
        "show_tooltip or add_tooltip",
    ),
    Rule(
        name="the number field",
        owner="editor/src/editor_number_field.cpp",
        # ImGui's own scalar fields are what a copy looks like: a drag
        # centres its value and an input starts it at the left, both with
        # the zeros that end its decimals, so the numbers of neighbouring
        # rows did not line up.
        pattern=r"\bImGui::(?:Drag|Input|Slider)"
        r"(?:Float|Int|Double|Scalar)N?\s*\(",
        remedy="include editor_number_field.h and use number_field, or the "
        "labelled fields of editor_inspector_widgets.h",
        # The slider's track, whose number beside it is a number_field.
        allowed=("editor/src/editor_inspector_widgets.cpp",),
    ),
    Rule(
        name="the editor's section header",
        owner="editor/src/editor_facet_controls.h",
        # ImGui's collapsing header is what a copy looks like: it paints its
        # frame in the selection colour, so the Inspector's components, the
        # import settings and the material's groups each read as selected
        # rows, and each opened from its own flag set.
        pattern=r"\bImGui::CollapsingHeader\s*\(",
        remedy="include editor_facet_controls.h and use section_header",
    ),
    Rule(
        name="the ASCII case fold and case-insensitive search",
        owner="core/include/engine/core/string_util.h",
        # Folding case with the C library is what a copy looks like: the
        # reference pickers, the asset query, the Log filter and the Add
        # Component menu each carried a case-insensitive substring loop,
        # and std::tolower answers by the C locale besides. The letter
        # arithmetic is the other shape: the Windows path identity, the
        # asset catalog's and identity's case-collision checks, the clip
        # cooker and the script property labels each shifted 'A' to 'a'
        # by hand.
        pattern=r"(?<![\w.])(?:std::)?to(?:lower|upper)\s*\("
        r"|-\s*'([Aa])'\s*\+\s*'(?!\1)[Aa]'"
        r"|'([Aa])'\s*-\s*'(?!\2)[Aa]'",
        remedy="include engine/core/string_util.h and use core::ascii_lower, "
        "core::ascii_upper or core::contains_ignoring_case",
    ),
    Rule(
        name="the name-token rule",
        owner="core/include/engine/core/string_util.h",
        # The letter, digit, '_', '-', '.' test written out is what a copy
        # looks like: asset labels and recording names each carried one,
        # and entity tags would have been the third.
        pattern=r"==\s*'_'\)\s*\|\|\s*\(\s*\w+\s*==\s*'-'\)\s*\|\|"
        r"\s*\(\s*\w+\s*==\s*'\.'\)",
        remedy="include engine/core/string_util.h and use "
        "core::name_token_is_valid",
    ),
    Rule(
        name="the collision pair filter",
        owner="physics/src/physics_internal.h",
        # One collider's layer tested against the other's mask is what a
        # copy looks like: resolve and CCD each carried one, so a filter
        # that learns the layer matrix in one place and not the other lets
        # a body tunnel through what it would otherwise hit.
        pattern=r"\.collisionLayer\s*&\s*\w+\.collisionMask\b",
        remedy="include physics_internal.h and use colliders_may_collide",
    ),
    Rule(
        name="the linear colour field",
        owner="editor/src/editor_inspector_widgets.cpp",
        # Calling ImGui's colour widget directly is what a copy looks like:
        # it shows the stored linear floats as display colours, so the
        # material, light and mesh tint pickers each showed a swatch lighter
        # than the colour the renderer drew.
        pattern=r"\bImGui::Color(?:Edit|Picker)[34]\s*\(",
        remedy="include editor_inspector_widgets.h and use "
        "inspector_linear_color3",
    ),
    Rule(
        name="rotation by the inverse",
        owner="math/include/engine/math/quat.h",
        # Rotating by a conjugate is a hand-written inverse rotation:
        # physics carried three before rotate_inverse and relative existed.
        pattern=r"rotate_vector\([^;]*conjugate\(",
        remedy="call engine::math::rotate_inverse() or relative()",
    ),
    Rule(
        name="the rotation axis accessors",
        owner="math/include/engine/math/quat.h",
        # Rotating a constant basis vector is reading an axis of the
        # rotation: the camera, the capture and inertia each spelled
        # forward, up or right that way.
        pattern=r"rotate_vector\(\s*(?:math::)?Vec3\(\s*-?[01]\.0F,\s*"
        r"-?[01]\.0F,\s*-?[01]\.0F\s*\)",
        remedy="call engine::math::forward(), back(), right() or up()",
    ),
    Rule(
        name="the exponential smoothing factor",
        owner="math/include/engine/math/interpolation.h",
        # One minus e to a negative power is what a hand-written
        # exponential approach computes: the exposure adaptation carried
        # one through libm's exp, which differs between platforms.
        pattern=r"1(?:\.0F?)?\s*-\s*(?:std::exp|(?<![\w:])expf?)\(\s*-",
        remedy="call engine::math::exp_decay_factor() or exp_decay()",
    ),
    Rule(
        name="the step-size-independent blend",
        owner="math/include/engine/math/interpolation.h",
        # A lerp whose fraction is a rate times the step converges at a
        # different speed when the step changes; the spring arm's lag did.
        pattern=r"(?<!\w)lerp\([^;]*\*\s*(?:dt|deltaTime|deltaSeconds)\s*\)",
        remedy="call engine::math::exp_decay(current, target, rate, dt)",
    ),
    Rule(
        name="angle wrapping",
        owner="math/include/engine/math/interpolation.h",
        # Comparing an angle against a pi constant is how a hand-written
        # wrap starts: the hinge joint carried a loop of them.
        pattern=r"(?:while|if)\s*\(\s*\w+\s*[<>]=?\s*-?\s*k\w*Pi\s*\)",
        remedy="call engine::math::wrap_angle() or delta_angle()",
        # core sits below math in the dependency graph, so the touch
        # gesture's one-turn correction cannot call the owner.
        allowed=("core/src/touch_input.cpp",),
    ),
    Rule(
        name="MCP message framing",
        owner="core/include/engine/core/mcp_server.h",
        # A buffer sized in MCP messages is what a framer looks like. The
        # stdio and socket transports and the engine_mcp relay each need
        # one, and a copy that skips the over-long-line or CRLF handling
        # stalls on a line that never fits or forwards a stray CR.
        pattern=r"\[\s*kMaxMcpMessageBytes\s*\*",
        remedy="declare an engine::core::McpLines and read it with "
        "mcp_lines_front and mcp_lines_pop",
    ),
    Rule(
        name="content path hiding",
        owner="content/src/asset_catalog.cpp",
        # Testing a name for a trailing '~' is how a walk starts deciding
        # for itself what is content. The packer's --init-meta walk knew
        # only the dot rule, so it gave sidecars to the project template's
        # '~' folder that the catalog never reads (#1401).
        pattern=r"(?:\bback\s*\(\s*\)|\])\s*==\s*'~'|ends_with\s*\(\s*'~'",
        remedy="include engine/content/asset_catalog.h and call "
        "is_hidden_content_path",
    ),
    Rule(
        name="pass target binding",
        owner="renderer/src/pass_target.cpp",
        # Binding a render target opens a fresh device view, which inherits
        # the last rectangle its id carried unless the pass sets one. Each
        # pass used to bind and set its rectangle by hand, and the comments
        # recorded the bugs where one did not (#1024).
        pattern=r"->bind_render_target\s*\(",
        remedy="include pass_target.h and call bind_pass_target, or "
        "unbind_pass_target to let go of an off-screen target",
    ),
    Rule(
        name="pass target clears",
        owner="renderer/src/pass_target.cpp",
        # A pass that clears by hand after its bind is one whose declaration
        # no longer says what it does with the target's contents: each pass
        # used to clear on its own, and a reader could not tell what a pass
        # left behind without reading its body (#1442).
        pattern=r"->clear\s*\(\s*ClearFlags",
        remedy="declare LoadOp::Clear in the pass's PassAttachments and "
        "bind with bind_pass_target",
    ),
    Rule(
        name="mesh draws",
        owner="renderer/src/mesh_draw.cpp",
        # Each pass used to turn a mesh into a device draw on its own, all of
        # the whole index buffer; once a mesh has sections, a pass doing
        # that draws every section with one material (#988).
        pattern=r"->draw_indexed(?:_instanced)?\s*\(",
        remedy="include mesh_draw.h and call draw_mesh_section or "
        "draw_mesh_section_instanced with the command's section",
        # The particle quad and the decal box are their passes' own
        # geometry, not meshes.
        allowed=("renderer/src/particle_pass.cpp", "renderer/src/decal_pass.cpp"),
    ),
    Rule(
        name="the camera of a cube map's face",
        owner="renderer/src/cube_faces.cpp",
        # The environment bakes, the reflection probes and the point
        # lights' shadow maps each carried the six views and the quarter-turn
        # projection, and all of them drew their faces upside down on every
        # device but OpenGL (#1670). The quarter turn is the evidence:
        # nothing else the renderer draws has that field of view.
        pattern=(
            r"(?<![\d.])1\.570[78]\d*"
            r"|(?<![\d.])3\.14159\d*[fF]?\s*/\s*2(?!\d)"
            r"|\bperspective(?:_zero_one)?\s*\(\s*[\w:]*(?:HalfPi|QuarterTurn)\b"
        ),
        remedy="include cube_faces.h and use cube_face_view, "
        "cube_face_projection and cube_face_back_cull",
        # The engine's own constant, and two widgets that turn by it.
        allowed=("math/include/engine/math/scalar.h",
                 "editor/src/editor_facet_controls.cpp",
                 "editor/src/editor_orientation_gizmo.cpp"),
    ),
    Rule(
        name="the environment bake loop",
        owner="renderer/src/command_buffer_ibl.cpp",
        # The reflections and the diffuse irradiance were baked by a loop
        # each, which had begun to differ (#947). Whoever draws into the
        # bakes' faces is baking.
        pattern=r"\bkBakeFaceFormats\b(?!\s*\{)",
        remedy="describe the map as a BakedCube and bake it with "
        "ensure_baked_cube",
    ),
    Rule(
        name="the shadow lookup's parameters",
        owner="renderer/src/shadow_lookup_params.cpp",
        # Asking a program for one of them by name is what a second set
        # starts with: the deferred and the forward program each had their
        # own members, resolver and upload for the same fifteen (#1673).
        pattern=r"\"u(?:Cascade|(?:Spot|Point)?Shadow)[A-Z]",
        remedy="hold a ShadowLookupParams (shadow_lookup_params.h) and call "
        "resolve_shadow_lookup and upload_shadow_lookup",
    ),
    Rule(
        name="loopback sockets",
        owner="core/include/engine/core/loopback_socket.h",
        # Opening a raw TCP socket or starting Winsock is what a second
        # socket layer looks like. The DAP server carried one beside the
        # MCP transport's, with its own Winsock lifetime, blocking mode and
        # no SIGPIPE guard; each OS file of the owner is where they belong.
        pattern=r"\bsocket\s*\(\s*AF_INET|\bWSAStartup\s*\(",
        remedy="include engine/core/loopback_socket.h and use loopback_listen, "
        "loopback_accept, loopback_send and loopback_read",
        allowed=("core/src/loopback_socket_posix.cpp",
                 "core/src/loopback_socket_windows.cpp"),
    ),
    Rule(
        name="the child-process runner",
        owner="core/include/engine/core/process.h",
        # Starting a program is what a copied runner does: the packer had
        # its own posix_spawn and CreateProcess launcher, and the shader
        # cook's suites ran the packer through std::system's shell (#421).
        # platform_run_in_place replaces this process with another one
        # (exec on POSIX, a wait in place on Windows), a different
        # primitive, so its CreateProcess stays. The runner's two backends
        # are where it starts programs.
        pattern=r"\bCreateProcess[AW]?\s*\(|\bposix_spawnp?\s*\("
        r"|(?<![\w.])v?fork\s*\(|\b_?popen\s*\(|\bstd::system\s*\("
        r"|\bSDL_CreateProcess\w*\s*\(",
        remedy="include engine/core/process.h and use run_process or "
        "ChildProcess",
        allowed=("core/src/platform_os_windows.cpp",
                 "core/src/platform_process_windows.cpp",
                 "core/src/platform_process_sdl.cpp"),
    ),
    Rule(
        name="the id an asset at a path has",
        owner="content/src/asset_catalog_paths.cpp",
        # Hashing a path is how a caller guessed an asset's session id
        # before the catalog kept one: material loading, the scripting
        # bridge, the editor and the mount walk each did, so an asset
        # moved in a session was looked up under an id nothing held
        # (#1606). The catalog gives the id (asset_id_for_path). The
        # table defines the hash; the packer keys its per-run cook graph
        # by it, which no session ever reads.
        pattern=r"\bmake_asset_id_from_path\s*\(",
        remedy="call content::asset_id_for_path(catalog, path)",
        allowed=("content/include/engine/content/asset_metadata.h",
                 "content/src/asset_catalog_table.cpp",
                 "tools/asset_packer/cook_stamp.cpp"),
    ),
    Rule(
        name="where a shader's cooked files are",
        owner="renderer/include/engine/renderer/shader_system.h",
        # The folder a shader's cook writes to and the shader system reads
        # from: the packer, the parameter registry and the program table
        # each built a cooked surface's path from its own copy of the name
        # (#1612). A comment may name the folder.
        pattern=r"^(?!\s*//)[^\"]*\"[^\"]*bgfx/cooked",
        remedy="include engine/renderer/shader_system.h and call "
        "cooked_shader_base_path or cooked_surface_index_path, or use "
        "kCookedShaderFolder",
    ),
)


# Test doubles consolidated into one shared fake. Production code may and
# must define these (the real device TU does), so they are checked only in
# the test tree.
TEST_RULES: tuple[Rule, ...] = (
    Rule(
        name="the test tool runner",
        owner="tests/tool_run.h",
        # Running a tool through a shell re-parses its arguments and, on
        # POSIX, returns a wait status rather than the exit code: five
        # shader-cook calls did, each wrapping the command line in the
        # quotes cmd.exe strips.
        pattern=r"\bstd::system\s*\(|\b_?popen\s*\(",
        remedy="include tests/tool_run.h and call engine::tests::run_tool()",
    ),
    Rule(
        name="the fake render device seam",
        owner="tests/fake_render_device.cpp",
        # Defining the seam is what a copied fake device starts with: the
        # renderer suites each carried one, with its own handle counter,
        # alive counts and failure switch beside it.
        pattern=r"(?<!\w)(?:initialize_|shutdown_)?render_device\(\)"
        r"\s*noexcept\s*\{",
        remedy="link tests/fake_render_device.cpp and configure "
        "engine::tests::fake_device() instead",
    ),
    Rule(
        name="the bundled-asset root walk",
        owner="tests/asset_root.h",
        # Probing a candidate directory for a bundled file is what the walk
        # looks like: 55 suites each carried one, under four names, each
        # probing a different file of the same assets directory.
        pattern=r"exists\([^;]*/\s*\"assets[/\"]"
        r"|weakly_canonical\(\s*candidate\b",
        remedy="include tests/asset_root.h and call "
        "engine::tests::enter_asset_root() or find_asset_root()",
    ),
    Rule(
        name="the test PNG encoder",
        owner="tests/png_fixture.h",
        # The chunk CRC polynomial and the header chunk name are what a
        # hand-written PNG encoder carries: three GPU suites each had one.
        pattern=r"0xEDB88320|\"IHDR\"",
        remedy="include tests/png_fixture.h and call "
        "engine::tests::encode_rgb8_png() or uniform_rgb8_png()",
    ),
    Rule(
        name="the render prep frame driver",
        owner="tests/render_prep_harness.h",
        # Enqueuing render prep by hand is where a copied driver starts:
        # four suites each carried the phase jobs, the enqueue and the end
        # of the frame, and every signature change had to touch all four.
        pattern=r"(?<!\w)enqueue_render_prep_pipeline\(",
        remedy="include tests/render_prep_harness.h and call "
        "engine::tests::run_render_prep()",
    ),
)


# Shader code consolidated into one header each.
SHADER_RULES: tuple[Rule, ...] = (
    Rule(
        name="the shadow map lookups",
        owner="engine_assets/shaders/bgfx/shadow_lookup.sh",
        # Reading one of the maps is what a second lookup does. The deferred
        # and the forward program each carried the whole set, so how far a
        # shadow starts from its caster had to be put right twice (#1673).
        pattern=r"\bu(?:Spot|Point)?Shadow(?:Atlas|Map\d|Matrix|PosFar)\b",
        remedy="include shadow_lookup.sh and call compute_directional_shadow, "
        "compute_spot_shadow or compute_point_shadow",
    ),
    Rule(
        name="the clip-depth and uv conventions",
        owner="engine_assets/shaders/bgfx/depth_convention.sh",
        # Asking which language it is compiled to is how a stage spells the
        # conventions itself: eight stages did beside the header.
        pattern=r"\bBGFX_SHADER_LANGUAGE_GLSL\b",
        remedy="include depth_convention.sh and use ENGINE_DEPTH_TO_NDC, "
        "ENGINE_CLIP_Z_TO_DEPTH, ENGINE_NDC_XY_TO_UV or ENGINE_UV_TO_NDC_XY",
        # Three other row orders that follow the language: the fullscreen
        # stage's own uv, the rows of maps in an atlas, and those of the
        # light table's tiles.
        allowed=("engine_assets/shaders/bgfx/fullscreen.vs.sc",
                 "engine_assets/shaders/bgfx/shadow_lookup.sh",
                 "engine_assets/shaders/bgfx/deferred_lighting.fs.sc"),
    ),
    Rule(
        name="the skinning of a vertex",
        owner="engine_assets/shaders/bgfx/skinning.sh",
        # Finding a joint by the vertex's indices is what a second copy does.
        # Six stages did.
        pattern=r"\ba_indices\s*[.\[]",
        remedy="include skinning.sh and use SKIN_MATRIX and skinned",
    ),
)


def audited_files(
    root: pathlib.Path, roots=AUDITED_ROOTS, suffixes=CPP_SUFFIXES
) -> list[pathlib.Path]:
    """Returns every file under the given roots with one of `suffixes`."""
    files: list[pathlib.Path] = []
    for name in roots:
        directory = root / name
        if not directory.is_dir():
            continue
        files.extend(
            path
            for path in directory.rglob("*")
            if path.is_file() and path.suffix.lower() in suffixes
        )
    return sorted(files)


def check_file(path: pathlib.Path, rel: str, rules=RULES) -> list[str]:
    """Returns one finding per copied-primitive hit in the file."""
    findings: list[str] = []
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return findings

    for rule in rules:
        if rel == rule.owner or rel in rule.allowed:
            continue
        for number, line in enumerate(lines, 1):
            if rule.pattern.search(line):
                findings.append(
                    f"  {rel}:{number}: re-implements {rule.name}, which "
                    f"{rule.owner} owns; {rule.remedy}"
                )
    return findings


def main() -> int:
    """Runs the audit and reports findings; exit 1 when any exist."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        default=str(pathlib.Path(__file__).resolve().parents[1]),
        help="repository root to audit (defaults to this checkout)",
    )
    args = parser.parse_args()
    root = pathlib.Path(args.root).resolve()

    findings: list[str] = []
    file_count = 0
    rule_sets = (
        (AUDITED_ROOTS, CPP_SUFFIXES, RULES),
        (("tests",), CPP_SUFFIXES, TEST_RULES),
        (SHADER_ROOTS, SHADER_SUFFIXES, SHADER_RULES),
    )
    for roots, suffixes, rules in rule_sets:
        for path in audited_files(root, roots, suffixes):
            file_count += 1
            findings.extend(
                check_file(path, path.relative_to(root).as_posix(), rules)
            )

    if findings:
        print("duplicate-primitive audit failed:")
        for finding in findings:
            print(finding)
        return 1

    rule_count = sum(len(rules) for _, _, rules in rule_sets)
    print(
        f"duplicate-primitive audit passed: {file_count} file(s), "
        f"{rule_count} consolidated primitive(s) checked"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
