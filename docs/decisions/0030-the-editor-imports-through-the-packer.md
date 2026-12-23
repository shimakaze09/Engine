# 0030 — The editor imports through the asset packer, as a child process

**Date:** 2026-12-20. Decided by the agent under the owner's standing
instruction to settle technical design from how established engines do
it (recorded on #1094).

**Status:** In force (#150). The contract is
`engine_integration_editor_reimport`, for a mesh, a texture and a sound from
the copied file to the project's next opening
`engine_integration_editor_import_restart`, for a surface
`engine_integration_editor_surface_cook`, for what appears in the project
by itself `engine_integration_editor_asset_import`,
`engine_integration_editor_asset_settle` and
`engine_integration_editor_outside_move`, for what changes there once it was
imported `engine_integration_editor_asset_changes` and
`engine_unit_editor_import_state`, for what is copied together with its
`.meta` `engine_integration_editor_asset_copies`,
`engine_unit_asset_identification_copies`, `engine_unit_copied_identities` and
`engine_unit_known_identities`, for a model renamed together with
its cook `engine_unit_cook_stamp_names`,
`engine_unit_asset_catalog_renamed_cook` and
`engine_integration_asset_packer_renamed_set` and, for the files an author
edits too, `engine_integration_asset_packer_authored_documents`,
`engine_unit_cooked_documents`, `engine_unit_document_mark` and
`engine_unit_asset_provenance`.

## Context

The importers (glTF to mesh, skeleton, clips, the model prefab, the
texture thumbnail) live only in `tools/asset_packer`. The editor could edit
a source's import settings but could not apply them: an author had to run
the packer by hand. A Reimport needs one of two shapes:

1. **Link the importers into the editor.** One process, no start-up cost,
   but the editor would carry cgltf, stb and every future importer, and a
   crash or hang in an importer on a malformed file takes the editor and
   its unsaved scene with it. The rules also keep tools out of the
   editor's dependencies.
2. **Run the packer as a child process.** The command line, CI and the
   editor then cook through one importer, so a cook cannot differ by who
   started it, and a crash ends only the child.

Established engines take the second shape where isolation matters:
Unity's parallel import runs model and texture importers in Asset Import
Worker processes, and Unreal compiles shaders in ShaderCompileWorker
processes. Both keep the editor responsive and survive a worker's crash.

## Decision

- The editor cooks a source by running the asset packer as a child
  process through core's one process runner (`engine/core/process.h`),
  the end of its output captured, where the packer says why a cook
  failed. The packer is built beside the editor and found there the way
  the engine's content is (`core::find_app_content_file`), or where
  `ENGINE_ASSET_PACKER` names one.
- The shader compiler ships with the packer: `shader_tools/` beside it
  holds shaderc and the bgfx headers a shader includes, and the engine
  shaders a surface is compiled into are the ones the editor loads
  (#1612). Every run of the packer is given all three, so a reimport and
  a rename (decision 0031) cook a surface alike, and an author sets
  nothing up first. An engine built without shaderc refuses to cook a
  surface, naming the option that builds it. HARFANG's asset compiler
  finds its shader compiler the same way, in `toolchains/` beside itself,
  and O3DE's looks for DXC under `Builders/` beside its executable.
- The packer compiles a cook's shader variants side by side (#1610): one
  shaderc process for each hardware thread but one, which is left to
  whoever waits on the cook, and two at least. Unity compiles a build's
  shaders the same way, with compiler processes "generally one per CPU
  core in your machine" (its manual, Shader compilation). What a cook
  writes and reports does not depend on which compile ends first: each
  binary is its own compile's, and a failure is the first in order
  (`engine_unit_shader_cook_parallel`).
- One cook runs at a time, polled each frame, so the editor keeps
  drawing. A request for a source already waiting joins it, since that
  cook reads the settings as they are when it starts. A cook past ten
  minutes is ended and reported. Shutdown waits for a running cook rather
  than leave its outputs and stamp out of step, and a move waits for one
  rather than move files it is reading or writing; a cook still queued
  then follows its source and cooks it where it went.
- The cook writes `<stem><cooked suffix>` beside the source when that is
  what the source was cooked to; else the output the catalog records for
  it, found by the source's identity and the local id the cook stamp
  gives it, so a source moved or renamed without its cooked files keeps
  them; else, for a first cook, that name. A surface's is its cooked
  index, in `bgfx/cooked/` beside it, where the shader system loads its
  binaries from. A cook is up to date only under the identity its source
  has now (`engine_integration_asset_packer_new_identity_recook`), so what
  a deleted source left there is not taken for the cook of another that
  was given its name.
- The loaded mesh follows the cook through the stamp: the editor's
  hot-reload poll reloads a mesh in use whose `.cookstamp` changed, so a
  command-line cook reaches it the same way. A loaded surface follows
  through the shader system's poll of its binaries. A cook that fails
  leaves the previous stamp, and the staged reload keeps the previous
  mesh. One that had replaced some of the outputs by then leaves its
  journal too, by which the next run cooks the source again even if the
  change it cooked for was undone (#1647).
- **A cook never takes a file from its author** (#1644). A model's
  materials and prefab are outputs of its cook, and the same files are
  what an author opens and saves in the editor. A cook replaces or
  retires one only while it is as a cook wrote it; any other file stays.
  One the stamp lists, or one with no `.meta`, stands for the source's: it
  remains an output, and once its change is undone, or it is deleted, the
  next cook writes the source's again. One the stamp does not list that
  has a `.meta` is an asset of its own that happens to have the name,
  whatever it holds: it is no output, or two references would name one
  file, and the model prefab names it as the material. The stamp records
  its identity, so the source is cooked again once the path is free or
  holds another asset. The packer says what it kept, warning once of each
  other one the source has for it, and the editor's log always shows such
  a warning. A load follows the same rule: the stamp certifies every other
  output, and a document may hold what its author wrote. Unreal's FBX
  scene import never writes over a material the project has, on import or
  reimport; Godot 3.5 imports a material it saved as a file again only
  once that file is deleted; and a change to a model in Unity leaves its
  extracted materials as they are. Here a material nobody changed still
  follows its source.
- **A document says itself that a cook wrote it.** Its last member,
  `"cookedHash"`, is a hash of the rest of its text, of the source's
  identity and of which of the source's documents it is. Once an author
  has changed the file, or copied another document over it, the mark is
  wrong or gone, while moving or renaming the source changes nothing. Hack
  Codegen's SignedSource marks generated code the same way, with a
  checksum of the file in the file, to tell that somebody edited it. The
  stamp alone cannot say so much: it knows nothing of a document that a
  stopped or a discarded cook left, or that came from another commit than
  its own, and nothing at all once it is deleted or damaged, and a packer
  going by it took files of its own for an author's and stopped updating
  them. It follows that an older cook's document that version control
  brings back is a cook's, and is replaced. The editor carries the mark
  through a save of a material, which stays the cook's until something in
  it changes, and leaves it out of a prefab it saves.
- **The stamp and the journal say what cooks made of each document.** By
  the stamp the packer knows one that an older build wrote without a mark,
  a checkout's CR LF line ends aside, warns of a kept one only when the
  source has changed its own, and cooks again when one is a cook's but not
  the last one's. A cook lists what it is about to write in a journal
  beside the stamp and deletes that once it has stamped its work, so one
  that stopped half way is run again, and what it wrote moves with its
  source.
- **A document is looked at once more before it is replaced**, when the
  new one is on storage beside it and only the rename is left, so one its
  author saves while the source cooks stays too. A save between that look
  and the rename is lost, since a rename replaces whatever is there.
- **The editor imports what appears in the project by itself** (#1637). It
  takes in what another program copied, moved or changed there when it opens
  the project, when it is asked to, and when its window gets the focus back,
  the moment at which Unity refreshes its asset database and Godot scans for
  changed files. It compares a signature of the folder first, made of paths,
  sizes and times, so coming back to an unchanged project opens no file. A
  watch on the folder (#953) would only tell it sooner.
  - A change is taken in once two looks, half a second apart or more, find
    the folder the same, or after a minute if they never do. A copy may
    bring a file's `.meta` after the file, and one the editor wrote in
    between would give the file a second identity. For the same reason a
    file another program still has open to write waits until it is closed,
    on Windows, the one system that tells. A refresh somebody asks for
    waits for nothing but such a file.
  - Identity comes first. A new file gets its `.meta`, and a moved one is
    known by the `.meta` that came with it, whatever name it took, another
    file's included, so references, open documents and what was loaded
    follow it. A Save of an open document that is no longer where it was
    takes the folder in first, or it would leave a second file there. What
    names a file by its path does not follow: rewriting it is part of a
    move the editor makes (decision 0031).
  - A cooked file's identity is the one its cook's stamp gives it, so one
    that no stamp lists has none. A material or prefab may also be its
    author's, and gets a `.meta` of its own then. Its name and its mark
    tell which it is. One named as a model's cook names its own waits while
    that cook has not finished, which would otherwise take it for an asset
    of the author's and leave its own out. One whose mark says that a
    finished cook wrote it gets no `.meta` either: its stamp was replaced,
    as when a checkout puts an older one back, so the Log names it, and the
    model's next cook lists it again.
  - A model may be renamed together with everything it was cooked to. The
    stamp lists the names the cook gave, which by then may be those of
    another model's files, but it was renamed with the others, so its own
    name says what theirs are now. A file the rename left out is still under
    the name the stamp lists, and counts while no other cook has that name.
    A material or prefab that had the new name before, and so has a `.meta`,
    is an asset of its own and stays one. The engine, the editor and the
    packer read every stamp by that one rule, and so does the check that says
    a loaded mesh is older than its model; only the check on committed
    content, `tools/check_asset_identity.py`, takes the names as listed, so
    that such a model is cooked again before it is committed. The files stay
    the assets they were, and what was loaded from them and what the editor
    has open follows at once. The editor then cooks the model again, which
    gives what was left out the new name too, so that a material its author
    changed is still the model's, and lists the names they all have.
  - A new model given the old name of one that was renamed is an asset of
    its own, and so is what it is cooked to. A record the renamed one still
    has there makes way for it, so what is placed of the one does not turn
    into the other.
  - A copy that brought the `.meta` along has the original's identity, and is
    given one of its own, everything else in its `.meta` kept (#1649). What was
    there before is the original: the project's per-user folder keeps which
    identity each file and folder had when the editor last took them in. A path
    that had the identity then keeps it, and any other that holds it is a copy.
    When none that had it does any more, the asset moved, and of several places
    it may have moved to it is the one with the shortest name, since a file
    manager lengthens a copy's. Godot goes by the same rule: it keeps the UID
    of each file between sessions, and gives a new file whose UID is that of a
    path which still exists another one. A copy put over another asset gets
    back the identity that one had, so what used it finds the copy. The copy
    of a model is then cooked as any new one is. The stamp that came with it
    is told from the original's, which holds the same identity, by the model
    that lies beside each, so nothing of the original is taken for the copy's.
    What is in a copied document stays as it is: a material or scene names
    what the original does.
  - Two files that already shared an identity when the editor first saw them,
    as after a merge, both keep it. Nothing says which of the two a reference
    means, so the editor does not choose: the Log names both and how to part
    them, and each keeps its own cooked files, since neither's cook writes to
    the other's. One of two that lie side by side, under names of their own,
    waits for an identity of its own: its cook would make every one of the
    other's assets a second time.
  - A folder that cannot be read, as one whose path is too long for Windows,
    is named in the Log and leaves out only what is in it.
  - An asset that is gone while documents use it is named once, with one of
    them and how many more there are (#1652). Godot lists as much when its
    author deletes a file in the editor, and when a scene it opens names one
    that is missing. What was loaded from the file stays in use, because the
    polls that reload an edited file take one that is gone for no edit, so
    nothing else would show it before the project is next opened. A file that
    is not where it was may have moved, so this is told of the folder as it
    was just taken in, once nothing is left to import that could make it
    again; of what a model was cooked to, right after its next cook.
  - Then each source never cooked, and each texture without a picture, goes
    to the packer through the same queue, one at a time and only while an
    author's own cook is not waiting. What each made shows in the Assets
    panel as soon as it is done, though listing a large project again for
    that takes at most a twentieth of the time while more are left; the
    folder is taken in after the last. Nothing starts by itself while the
    scene plays: a cook would take the processor from it and change meshes
    under it. Nor does it while a change settles, which what it writes
    would unsettle: what was copied in meanwhile is taken in first.
  - What changed since it was imported goes to the packer after that (#150).
    Which sources those are is told in two steps, as Godot tells it: it
    compares the times of a file and of its settings with those it remembers,
    looks whether what it imported them to is there, and hashes any of it only
    where that says something. The editor keeps one number for each source, by
    the names, sizes and times of the files its import read and of those it
    made, and asks the packer about each source that has another number now.
    The packer goes by what is in the files, so it cooks those that changed.
    With any other it is done at once, and the editor remembers it as it is:
    a file that was only written again costs a look, not a cook.
  - An import reads the source, its settings, those of the folders it is in,
    and every file the stamp of its last cook lists, there or not; the packer
    counts too. What it made counts like what it read, so an output that was
    deleted, or that a checkout brought from another cook, is made again.
    Unity imports an asset again in the same way once anything it depends on
    has changed, whether that is known beforehand or only its import tells.
  - Only the stamp of a cook says what that read, and any of it may have
    changed while it ran, so a source that was just cooked is asked about once
    more when the folder was listed again. Once only: what the packer never
    finds as it left it would be cooked for ever.
  - The numbers are kept between sessions, in the project's per-user folder,
    since every checkout gives its files times of its own. Opening a project
    asks only about what changed since, and where there are none yet, as on
    another machine, about every source once, in the background.
  - An import setting is saved as it is edited, and is such a change: a model
    whose author does not press Reimport is cooked with it when the folder is
    next taken in.
  - A source that failed is tried again once a file its cook could read, its
    import settings, or what its last cook made change, or an author asks for
    a refresh. A broken model would otherwise be cooked at every return to the
    editor. What it was cooked to before stays in use until then.
  - Where two sources cook to one name, the first keeps it. The second
    cook would replace what every reference to the first's names.
- An agent reaches it through `asset_reimport` and
  `asset_reimport_status`, and the imports through `asset_refresh` and
  `asset_import_status` (decision 0027).

## Consequences

- Each cook pays a process start, and so does each look at a source that
  turns out to be up to date: 0.03 s for a model of the island sample (Debug
  build, Windows, 2026-12-24). A single reimport does not notice; a bulk
  reimport of a project, the first import of one cloned without its cooked
  files, and the first opening of one on another machine do, and are a
  reason to let the packer take several sources in one run, not to link it
  in.
- The catalog is built by the mount walk, so a cook from the editor
  catalogues its own outputs: when a reimport succeeds, the editor reads
  the cook's stamp into the catalog (`content::register_cook_outputs`),
  as Unity's asset database refresh takes in one changed asset rather
  than the project. A source cooked for the first time can be placed and
  referenced at once (#1600). What another program changed is found by
  walking the mount again, which keeps the record and id of a file that
  moved.
- An edit that keeps the size and the time of a file is not noticed.
  Reimport looks into the files whatever their times say.
- The importers stay free to depend on what tools may, and the editor
  stays free of them.
