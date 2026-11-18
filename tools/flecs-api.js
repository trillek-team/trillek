/**
 * flecs-api.js — cross-platform helpers for the Flecs Remote (REST) API.
 *
 * The engine starts the Flecs Remote API automatically (see engine/ecs/flecs_remote and the
 * project AI instructions); Trillek's Client listens on http://localhost:27760, or on the port in FLECS_REST_PORT
 * when the game was launched with it (this client reads the same variable). This module wraps the REST
 * endpoints that are useful when inspecting or driving a running game from an agent or the
 * terminal — querying entities/components and mutating component state (e.g. switching the
 * active scene without touching the keyboard).
 *
 * Modelled on the flecs.js client (`connect(host).query(expr)`), but implemented with the
 * built-in global `fetch` (Node 18+) so it runs cross-platform with no dependencies. The
 * official `flecs` npm package is a maintained alternative, but was last published in 2023 and
 * lagged the current REST API — hence this small in-repo wrapper.
 *
 * Flecs Remote API reference (endpoints + options):
 *   Overview:         https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html
 *   JavaScript lib:   https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#javascript-library
 *   GET  query:       https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#get-query
 *   GET  entity:      https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#get-entity
 *   PUT  component:   https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#put-component
 *   DELETE component: https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#delete-component
 *
 * Endpoints used:
 *   GET    /query?expr=<expr>&<opts>        run a query
 *   GET    /entity/<path>?<opts>            fetch one entity
 *   PUT    /component/<path>?component=<c>  add a tag, or set a value with &value=
 *   DELETE /component/<path>?component=<c>  remove a component/tag
 *
 * Notes:
 *   - Anonymous entities are addressed by id as "#<id>" (e.g. "#768").
 *   - Component/type names use dot paths, e.g. "engine.ecs.Transform" or the scene activation
 *     tag "engine.scene.SceneManagementModule.Active".
 *
 * Library usage:
 *   const { connect } = require("./flecs-api");
 *   const flecs = connect();                       // defaults to localhost:27760
 *   console.log(await flecs.query("engine.ecs.Transform", { entityIds: true }));
 *   await flecs.switchScene("Cube");               // move the Active scene tag to the Cube scene
 *
 * CLI usage:
 *   node flecs-api.js query  "engine.scripting.ScriptComponent" --entity-ids // Fully qualified component name
 *   node flecs-api.js query  "game.A, game.B" --values --compact  // one line per match: name, then each value
 *   node flecs-api.js get    Transform avatar_18     // one component's value as one line of JSON
 *   node flecs-api.js get    trillek.aim.AimClientModule.Aim                // a singleton's value: give the full path
 *   node flecs-api.js entity FallingCube.CubeJumpScript
 *   node flecs-api.js add    "#768" engine.scene.SceneManagementModule.Active
 *   node flecs-api.js remove "#765" engine.scene.SceneManagementModule.Active
 *   node flecs-api.js set engine.render.RenderModule.AmbientLight '{"intensity":0.8}'      // singleton value
 *   node flecs-api.js set engine.spatial.SpatialModule.Transform '{"position":{"x":1,"y":0,"z":2}}' Player  // one entity
 *   node flecs-api.js switch-scene Cube        // switch by scene identity name (preferred)
 *   node flecs-api.js switch-scene "#807"      // ...or by raw runtime id
 *   node flecs-api.js scenes                   // scene(s) currently carrying Active
 *   node flecs-api.js list-scenes              // all scenes: identity name, id, active flag
 *   node flecs-api.js pause            // add the Paused tag (freezes Pausable systems)
 *   node flecs-api.js resume           // remove the Paused tag
 *   node flecs-api.js toggle-pause     // flip the current pause state
 *   node flecs-api.js list-buttons     // all UI Button entities: id, name, label
 *   node flecs-api.js click PlayButton // fire a UI button's OnClick (by name or #id)
 *   node flecs-api.js override-input '{"mouse":{"left":{"pressed":true}}}'   // mouse only
 *   node flecs-api.js press-keys "D LeftShift" 400   // hold keys (KeyCode names) for 400 ms
 *   node flecs-api.js restore-input
 *   node flecs-api.js find FloorGrid           // full dot-path(s) of a component, for query
 *   node flecs-api.js wait                     // poll until the REST server answers (after launch)
 *   node flecs-api.js wait FloorGrid 60000     // ...and until that component exists (right game?)
 *   (append --host http://host:port, or set FLECS_HOST / FLECS_REST_PORT, to target another server)
 */

"use strict";

// Application-specific full path of the scene-activation tag. Scenes are entities carrying a
// SceneComponent; adding this tag activates one (see engine/scene/scene_module.cpp).
const SCENE_ACTIVE_TAG = "engine.scene.SceneManagementModule.Active";

// Full path of the SceneComponent that marks an entity as a scene (registered inside
// SceneManagementModule). Every scene entity carries this component plus a single identity tag
// named "<Name>SceneTag" (e.g. game.CubeSceneTag), added by scene::RegisterScene<Tag>(). Scenes
// are resolved by that tag's short name ("Cube", "Title", "Tilemap") — stable across launches,
// independent of runtime-assigned entity ids. See the Framework's engine/scene/scene.hpp.
const SCENE_COMPONENT = "engine.scene.SceneManagementModule.SceneComponent";
const SCENE_TAG_SUFFIX = "SceneTag";

// Full path of the InputState singleton component (engine/input/input_components.hpp). The
// singleton value is stored on the component's own entity, so it is addressed by that entity.
const INPUT_STATE_COMPONENT = "engine.input.InputState";

// Systems that write the InputState singleton every frame: InputPoll (PreUpdate) copies live
// platform input in, InputResetFrameState (PostUpdate) clears the per-frame "pressed"/scroll
// flags. Disabling both lets an injected InputState value persist so scripts can observe it.
const INPUT_DRIVER_SYSTEMS = ["InputPoll", "InputResetFrameState"];

// Full path of the KeyOverride singleton (engine/input/input_components.hpp). InputPoll treats the
// KeyCode names in its space-separated `held` string as physically held keys.
const KEY_OVERRIDE_COMPONENT = "engine.input.InputModule.KeyOverride";

// UI component/tag paths (registered inside engine::ui::UIModule). Adding the click-request tag to
// a Button entity makes the UI module fire that button's OnClick handler + SoundEffect on the next
// frame, exactly like a real mouse click — the programmatic way to drive the UI over REST.
const UI_BUTTON_COMPONENT = "engine.ui.UIModule.Button";
const UI_CLICK_REQUEST_TAG = "engine.ui.UIModule.UIClickRequest";

// REST route segment for an entity. Paths are written in Flecs dot form ("engine.input.InputState",
// "FallingCube.CubeJumpScript") but the REST server resolves "/"-separated paths, so a nested dotted
// path would come back "not found". Raw "#<id>" references pass through unchanged.
function entityRoute(path) {
	if (path.startsWith("#")) return encodeURIComponent(path);
	return path.split(".").map(encodeURIComponent).join("/");
}

class FlecsClient {
	constructor(baseUrl = "http://localhost:27760") {
		this.baseUrl = baseUrl.replace(/\/$/, "");
	}

	// Low-level request. Returns parsed JSON when possible, otherwise the raw text.
	async request(method, path, query) {
		let url = this.baseUrl + path;
		if (query) {
			const params = Object.entries(query)
				.filter(([, v]) => v !== undefined && v !== null)
				.map(([k, v]) => `${k}=${encodeURIComponent(v)}`);
			if (params.length) url += "?" + params.join("&");
		}

		const res = await fetch(url, {method});
		const text = await res.text();
		try {
			return JSON.parse(text);
		} catch {
			return text;
		}
	}

	// Run a query expression, e.g. "engine.ecs.Transform, engine.audio.AudioModule.SoundEffect".
	// Component names MUST use the full Flecs dot-path (C++ namespace + module class for
	// components registered inside a module constructor). An unresolved identifier throws an
	// exception in the game process, which will crash it — always use a qualified path.
	//
	// Path conventions for this engine:
	//   engine.<ns>.<type>               — registered directly on world (e.g. engine_context.cpp)
	//   engine.<ns>.<ModuleClass>.<type> — registered inside world.import<Module>() constructor
	//
	// Examples:
	//   engine.ecs.Transform                      (registered directly, engine::ecs namespace)
	//   engine.audio.AudioModule.SoundEffect      (inside AudioModule constructor)
	//   engine.render.RenderModule.DirectionalLight
	//   engine.input.InputModule.InputState       (use as singleton; registered in InputModule)
	//   engine.scene.SceneManagementModule.Active (tag, registered in SceneManagementModule)
	query(expr, {entityIds = false, values = false, fullPaths = false, tryQuery = true} = {}) {
		return this.request("GET", "/query", {
			expr,
			entity_ids: entityIds ? "true" : undefined,
			values: values ? "true" : undefined,
			full_paths: fullPaths ? "true" : undefined,
			// tryQuery=true tells Flecs REST not to throw an HTTP error on query failure.
			// Without it, an unresolved identifier throws a C++ exception inside the game process,
			// crashing it. Always keep this enabled so bad queries return an error JSON instead.
			try: tryQuery ? "true" : undefined,
		});
	}

	// Fetch a single entity by path ("FallingCube", "FallingCube.CubeJumpScript", "#768").
	// https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#get-entity
	entity(path, {values = false} = {}) {
		return this.request("GET", "/entity/" + entityRoute(path), {
			values: values ? "true" : undefined,
		});
	}

	// Add a tag, or set a component value (pass `value` as a JSON/flecs-expr payload string).
	// https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#put-component
	addComponent(path, component, value) {
		return this.request("PUT", "/component/" + entityRoute(path), {component, value});
	}

	// Set a component's value from a JSON object. `entity` defaults to the component itself, which is
	// where a singleton's value lives; the REST server merges the given fields into the current value.
	// Polls until a read-back shows the new value, since REST writes apply on the next frame.
	async setComponent(component, value, entity = component) {
		const payload = typeof value === "string" ? value : JSON.stringify(value);
		const result = await this.addComponent(entity, component, payload);
		if (result && result.error) return result;
		const wanted = JSON.parse(payload);
		const leaf = String(component).split(".").pop();
		const applied = await this.waitFor(async () => {
			const info = await this.entity(entity, {values: true});
			const components = (info && info.components) || {};
			const current = Object.entries(components).find(([k]) => k === component || k.split(".").pop() === leaf);
			return current && Object.entries(wanted).every(([k, v]) => JSON.stringify(current[1][k]) === JSON.stringify(v));
		});
		return {entity, component, applied};
	}

	// One component's value on an entity, or undefined when the entity lacks it. `entity` defaults to the component
	// itself, where a singleton's value lives. `component` is its full dot-path or just its leaf name.
	async getComponent(component, entity = component) {
		const info = await this.entity(entity, {values: true});
		if (!info || info.error) return {error: (info && info.error) || `no entity ${entity}`};
		const components = info.components || {};
		const leaf = String(component).split(".").pop();
		const found = Object.entries(components).find(([k]) => k === component || k.split(".").pop() === leaf);
		return found ? {value: found[1]} : {error: `${entity} has no ${component}`};
	}

	// Remove a component/tag from an entity.
	// https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#delete-component
	removeComponent(path, component) {
		return this.request("DELETE", "/component/" + entityRoute(path), {component});
	}

	// Enable or disable an entity (toggles the Disabled tag) or a single component on it.
	// Useful for pausing a system without a rebuild, e.g. toggle("#600", false) to stop InputPoll.
	// https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html#put-toggle
	toggle(path, enable, component) {
		return this.request("PUT", "/toggle/" + entityRoute(path), {
			enable: enable ? "true" : "false",
			component,
		});
	}

	// List scene entities that currently carry the Active tag.
	scenes(activeTag = SCENE_ACTIVE_TAG) {
		return this.query(activeTag, {entityIds: true});
	}

	// Enumerate every registered scene: each entity carrying a SceneComponent, with its identity
	// tag resolved to a short scene name and its current Active flag. Each scene entity is fetched
	// once to read its tag list (the identity tag is the one whose leaf ends in "SceneTag").
	async sceneRows() {
		const res = await this.query(SCENE_COMPONENT, {entityIds: true});
		const results = (res && res.results) || [];
		const rows = [];
		for (const r of results) {
			const ref = r.name && String(r.name).startsWith("#") ? r.name : "#" + r.id;
			const info = await this.entity(ref);
			const tags = (info && info.tags) || [];
			const idTag = tags.find((t) => String(t).split(".").pop().endsWith(SCENE_TAG_SUFFIX));
			const leaf = idTag ? String(idTag).split(".").pop() : null;
			const scene = leaf ? leaf.slice(0, -SCENE_TAG_SUFFIX.length) : null;
			rows.push({scene, id: ref, active: tags.includes(SCENE_ACTIVE_TAG)});
		}
		return rows;
	}

	// Resolve the runtime "#<id>" of the scene whose identity tag short-name is `name`
	// (e.g. "Cube" -> game.CubeSceneTag). Case-insensitive. Returns null if no such scene exists.
	async sceneIdentityEntity(name) {
		const want = String(name).toLowerCase();
		const rows = await this.sceneRows();
		const hit = rows.find((row) => row.scene && row.scene.toLowerCase() === want);
		return hit ? hit.id : null;
	}

	// Accept either a raw entity ref ("#807") or a scene identity name ("Cube") and return a
	// concrete "#<id>" address. Identity names are preferred — they are stable across launches.
	async resolveSceneRef(ref) {
		if (typeof ref === "string" && ref.startsWith("#")) return ref;
		return this.sceneIdentityEntity(ref);
	}

	// List every registered scene with its identity name, runtime id, and active flag.
	async listScenes() {
		return this.sceneRows();
	}

	// Move the scene Active tag to the target scene: remove it from every entity that currently
	// has it, then add it to the target. `target` may be a scene identity name ("Cube") or a
	// raw "#<id>". Mirrors engine::scene::ActivateScene in C++.
	async switchScene(target, activeTag = SCENE_ACTIVE_TAG) {
		const targetSceneEntity = await this.resolveSceneRef(target);
		if (!targetSceneEntity) throw new Error(`No scene found for "${target}"`);
		const current = await this.query(activeTag, {entityIds: true});
		const results = (current && current.results) || [];
		for (const result of results) {
			if (result.name) await this.removeComponent(result.name, activeTag);
		}
		await this.addComponent(targetSceneEntity, activeTag);
		// Adds are deferred a frame or two (applied on the next world.progress, then observers
		// run). Wait until the target actually carries the Active tag before returning.
		await this.waitFor(async () => {
			const now = await this.query(activeTag, {entityIds: true});
			return ((now && now.results) || []).some((r) => this.entityMatches(r, targetSceneEntity));
		});
		return this.scenes(activeTag);
	}

	// Resolve entities matching a set of leaf names (from a query) to their "#<id>" addresses.
	// Systems and singleton components live under module scopes, so addressing them by id avoids
	// depending on their full path.
	async resolveEntityIds(queryExpr, leafNames) {
		const res = await this.query(queryExpr, {entityIds: true});
		const results = (res && res.results) || [];
		const wanted = new Set(leafNames);
		const found = {};
		for (const r of results) {
			if (r.name && wanted.has(r.name)) found[r.name] = "#" + r.id;
		}
		return found;
	}

	// Poll `fn` (sync or async, returns truthy when the condition holds) until it succeeds or the
	// attempts run out. Flecs REST mutations are deferred — commands apply on the next progress
	// tick and observers run a frame later — so read-after-write needs a short retry window rather
	// than a blind sleep. Returns true if the condition was observed, false on timeout.
	async waitFor(fn, {tries = 12, delayMs = 30} = {}) {
		for (let i = 0; i < tries; i++) {
			try {
				if (await fn()) return true;
			} catch {
				/* transient REST error mid-poll; retry */
			}
			await new Promise((r) => setTimeout(r, delayMs));
		}
		return false;
	}

	// Does a query result row refer to the given entity ref? Handles both "#<id>" addresses and
	// named/full-path entities.
	entityMatches(result, entityRef) {
		if (typeof entityRef === "string" && entityRef.startsWith("#")) {
			return String(result.id) === entityRef.slice(1);
		}
		return result.name === entityRef;
	}

	// Whether `entityRef` currently has `component`, checked via a query on the component (works
	// for tags and data components). Returns null when `component` is addressed by raw #id and so
	// cannot be used as a query expression (caller should treat null as "unverifiable").
	async hasComponent(entityRef, component) {
		if (typeof component === "string" && component.startsWith("#")) return null;
		const res = await this.query(component, {entityIds: true, fullPaths: true});
		const results = (res && res.results) || [];
		return results.some((r) => this.entityMatches(r, entityRef));
	}

	// Override live input: disable InputPoll, inject the given state for several frames (to
	// outlast InputResetFrameState's pressed-flag clear), then re-enable InputPoll.
	// Uses toggle() — the only safe way to pause a pipeline system via REST. Adding
	// flecs.core.Disabled directly corrupts Flecs pipeline stats (stats.c assert).
	// The singleton entity is addressed by numeric id as both path and component param.
	async overrideInput(state, {frames = 6, intervalMs = 150} = {}) {
		const sysList = await this.resolveEntityIds("flecs.system.System", INPUT_DRIVER_SYSTEMS);
		const pollId = sysList["InputPoll"];
		if (!pollId) throw new Error("InputPoll system not found");
		const compIds = await this.resolveEntityIds("flecs.core.Component", ["InputState"]);
		const entityId = compIds["InputState"];
		if (!entityId) throw new Error("InputState component entity not found");
		await this.toggle(pollId, false);
		const value = typeof state === "string" ? state : JSON.stringify(state);
		for (let i = 0; i < frames; i++) {
			await this.addComponent(entityId, entityId, value);
			await new Promise((r) => setTimeout(r, intervalMs));
		}
		await this.toggle(pollId, true);
		return {entityId, frames};
	}

	// Hold keyboard keys (KeyCode names: "W", "Up", "LeftShift", "Space", ...) for `ms`, then release
	// them. Goes through InputPoll, so game code sees an ordinary press: `pressed` on the first frame,
	// held after. Unknown names are logged by the game and ignored.
	async pressKeys(names, ms = 500) {
		const held = names.join(" ");
		const pressed = await this.setComponent(KEY_OVERRIDE_COMPONENT, {held});
		if (pressed && pressed.error) return pressed;
		await new Promise((r) => setTimeout(r, ms));
		await this.setComponent(KEY_OVERRIDE_COMPONENT, {held: ""});
		return {held, ms};
	}

	// Re-enable InputPoll if overrideInput was interrupted.
	async restoreInput() {
		const sysList = await this.resolveEntityIds("flecs.system.System", INPUT_DRIVER_SYSTEMS);
		const pollId = sysList["InputPoll"];
		if (pollId) await this.toggle(pollId, true);
		return {restored: pollId};
	}

	// Resolve the Paused tag's component entity ("#<id>"). Registered lazily under the scene
	// module, so it is addressed by id rather than a hard-coded path.
	async pausedTagId() {
		const ids = await this.resolveEntityIds("flecs.core.Component", ["Paused"]);
		return ids["Paused"] || null;
	}

	// Whether the world currently carries the Paused tag (i.e. the active scene is paused).
	async isPaused() {
		const id = await this.pausedTagId();
		if (!id) return false;
		const res = await this.query(id, {entityIds: true});
		return !!(res && res.results && res.results.length);
	}

	// Pause or resume the active scene by adding/removing the Paused tag on its own singleton
	// entity — the REST equivalent of world.add<scene::Paused>() / world.remove<...>(). The
	// scene-management observer reacts and swaps the pipeline, so this mirrors pressing ESC.
	async setPaused(paused) {
		const id = await this.pausedTagId();
		if (!id) throw new Error("Paused tag not found — is a scene with pausable systems loaded?");
		if (paused) await this.addComponent(id, id);
		else await this.removeComponent(id, id);
		// The tag add/remove is deferred and the pipeline-swap observer runs a frame later, so
		// confirm the world actually reached the requested pause state before returning.
		const confirmed = await this.waitFor(async () => (await this.isPaused()) === paused);
		return {paused, entityId: id, confirmed};
	}

	// Flip the current pause state.
	async togglePause() {
		const paused = await this.isPaused();
		return this.setPaused(!paused);
	}

	// Resolve a button reference (a raw "#id", a full dot-path, or a bare leaf name like
	// "PlayButton") to a concrete "#<id>" address. Leaf names are convenient but are not valid REST
	// paths for nested entities (e.g. TitleUI.PlayButton), so match them against the Button set.
	async resolveButtonRef(target) {
		if (typeof target === "string" && target.startsWith("#")) return target;
		const res = await this.query(UI_BUTTON_COMPONENT, {entityIds: true, fullPaths: true});
		for (const r of (res && res.results) || []) {
			const name = String(r.name || "");
			if (name === target || name.split(".").pop() === target) return "#" + r.id;
		}
		return target; // fall back: assume it is already a valid entity path
	}

	// Trigger a UI button by adding the UIClickRequest tag. `target` is a button address — a raw
	// "#<id>", a full path, or a bare name ("PlayButton"; see listButtons). The UI module consumes
	// the tag on the next frame, firing the button's OnClick handler and SoundEffect, then removes
	// it. Waits until the tag has been consumed before returning.
	async click(target) {
		const ref = await this.resolveButtonRef(target);
		await this.addComponent(ref, UI_CLICK_REQUEST_TAG);
		const consumed = await this.waitFor(async () => {
			const still = await this.query(UI_CLICK_REQUEST_TAG, {entityIds: true});
			return !((still && still.results) || []).some((r) => this.entityMatches(r, ref));
		});
		return {target, ref, consumed};
	}

	// Resolve a component's leaf name ("FloorGrid") to its full dot-path(s) for use in query():
	// exact leaf matches first, else case-insensitive substring matches. Saves guessing which
	// module scope a type was registered under.
	async findComponent(leaf) {
		const res = await this.query("flecs.core.Component");
		const rows = (res && res.results) || [];
		const pathOf = (r) => (r.parent ? `${r.parent}.${r.name}` : r.name);
		const exact = rows.filter((r) => r.name === leaf).map(pathOf);
		if (exact.length) return exact;
		const needle = String(leaf).toLowerCase();
		return rows.filter((r) => String(r.name).toLowerCase().includes(needle)).map(pathOf);
	}

	// Poll until the REST server answers (e.g. right after launching the game). With `component`,
	// also wait until a component with that leaf name is registered: this confirms the game on the
	// port is the one you launched, not another running instance.
	async waitReady({component, timeoutMs = 30000, intervalMs = 250} = {}) {
		const start = Date.now();
		let answered = false;
		while (Date.now() - start < timeoutMs) {
			try {
				await this.request("GET", "/world");
				answered = true;
				if (!component) return {ready: true, ms: Date.now() - start};
				const paths = await this.findComponent(component);
				if (paths.some((p) => p.split(".").pop() === component)) {
					return {ready: true, ms: Date.now() - start, component: paths};
				}
			} catch {
				/* server not up yet */
			}
			await new Promise((r) => setTimeout(r, intervalMs));
		}
		if (!answered) throw new Error(`No Flecs REST server answered within ${timeoutMs} ms (did the game start?)`);
		throw new Error(
			`The server is up but registered no component "${component}" within ${timeoutMs} ms ` +
				`(the leaf must be a component, not an entity; or another game holds the port)`
		);
	}

	// List every UI Button entity with its address and label, so buttons (including anonymous ones
	// created by the factories) can be discovered and clicked by id or full path.
	async listButtons() {
		const res = await this.query(UI_BUTTON_COMPONENT, {entityIds: true, fullPaths: true, values: true});
		const out = [];
		for (const r of (res && res.results) || []) {
			const value = r.values && r.values[0];
			out.push({id: "#" + r.id, path: r.name || null, label: value ? value.label : undefined});
		}
		return out;
	}
}

// flecs.js-style entry point.
function connect(host = "http://localhost:27760") {
	return new FlecsClient(host);
}

module.exports = {
	FlecsClient,
	connect,
	SCENE_ACTIVE_TAG,
	INPUT_STATE_COMPONENT,
	INPUT_DRIVER_SYSTEMS,
	KEY_OVERRIDE_COMPONENT,
	UI_BUTTON_COMPONENT,
	UI_CLICK_REQUEST_TAG
};

// ---- CLI ----
async function main(argv) {
	const args = argv.slice(2);

	// Extract --host and boolean flags; keep positional args in order.
	let host = process.env.FLECS_HOST || `http://localhost:${process.env.FLECS_REST_PORT || 27760}`;
	const flags = new Set();
	const positional = [];
	for (let i = 0; i < args.length; i++) {
		const a = args[i];
		if (a === "--host") host = args[++i];
		else if (a.startsWith("--")) flags.add(a.slice(2));
		else positional.push(a);
	}

	const [verb, arg1, arg2] = positional;
	const flecs = connect(host);
	const opts = {
		entityIds: flags.has("entity-ids"),
		values: flags.has("values"),
		fullPaths: flags.has("full-paths"),
	};

	const print = (r) => console.log(typeof r === "string" ? r : JSON.stringify(r, null, 2));

	switch (verb) {
		case "query": {
			// Guard: an unresolved component name throws a C++ exception inside the game process,
			// crashing it. Require every term to be a dotted module path ("engine.", "flecs." built-ins
			// such as flecs.system.System, or a Game Target's module like "<game>.") so bare names
			// like "SoundEffect" (which will fail) are caught early.
			const terms = (arg1 || "").split(",").map((t) => t.trim());
			const unqualified = terms.filter(
				(t) => t && !t.startsWith("(") && !t.startsWith("#") && !t.includes(".")
			);
			if (unqualified.length) {
				console.error(
					`[flecs-api] Query term(s) appear unqualified: ${unqualified.join(", ")}\n` +
					`Components registered in a module constructor need the full dot-path, e.g.:\n` +
					`  engine.audio.AudioModule.SoundEffect  (not SoundEffect)\n` +
					`  engine.ecs.Transform                  (registered directly, no module class)\n` +
					`An unresolved identifier crashes the game process. Aborting.`
				);
				process.exitCode = 1;
				break;
			}
			const result = await flecs.query(arg1, opts);
			if (!flags.has("compact") || !result || !Array.isArray(result.results)) {
				print(result);
				break;
			}
			// One line per match: its name, then each term's value (with --values) as one-line JSON.
			for (const r of result.results) {
				const values = (r.fields && r.fields.values) || [];
				console.log([r.name ?? `#${r.id}`, ...values.map((v) => JSON.stringify(v))].join("\t"));
			}
			break;
		}
		case "get": {
			// arg1 = component (full dot-path or leaf), optional arg2 = entity (defaults to the singleton).
			const got = await flecs.getComponent(arg1, arg2 || arg1);
			if (got.error) {
				console.error(`[flecs-api] ${got.error}`);
				process.exitCode = 1;
				break;
			}
			console.log(JSON.stringify(got.value));
			break;
		}
		case "entity":
			print(await flecs.entity(arg1, opts));
			break;
		case "add":
			print(await flecs.addComponent(arg1, arg2));
			break;
		case "set": {
			// arg1 = component path, arg2 = JSON value, optional 3rd = entity (defaults to the singleton).
			// Guard: swapped arguments, or JSON mangled by shell quoting, would otherwise surface as a misleading
			// "entity not found".
			let value;
			try {
				value = JSON.parse(arg2);
			} catch {
				value = undefined;
			}
			if (value === null || typeof value !== "object") {
				console.error(
					`[flecs-api] set's second argument is not a JSON object: ${arg2}\n` +
					`Usage: set <component> <json> [entity]\n` +
					`If the JSON is in place, check that the shell's quoting left it intact.`
				);
				process.exitCode = 1;
				break;
			}
			print(await flecs.setComponent(arg1, arg2, positional[3] || arg1));
			break;
		}
		case "remove":
			print(await flecs.removeComponent(arg1, arg2));
			break;
		case "toggle":
			print(await flecs.toggle(arg1, arg2 !== "false", positional[3]));
			break;
		case "switch-scene":
			// arg1 may be a scene identity name ("Cube", "Title", "Tilemap") or a raw "#<id>".
			print(await flecs.switchScene(arg1));
			break;
		case "scenes":
			print(await flecs.scenes());
			break;
		case "list-scenes":
			print(await flecs.listScenes());
			break;
		case "override-input":
			// arg1 is a component-value expression (JSON). Defaults to a held left mouse click.
			print(await flecs.overrideInput(arg1 || '{"mouse":{"left":{"pressed":true}}}'));
			break;
		case "press-keys":
			// arg1: space- or comma-separated KeyCode names; arg2: hold time in ms (default 500).
			print(await flecs.pressKeys(String(arg1 || "").split(/[\s,]+/).filter(Boolean), arg2 ? Number(arg2) : undefined));
			break;
		case "restore-input":
			print(await flecs.restoreInput());
			break;
		case "pause":
			print(await flecs.setPaused(true));
			break;
		case "resume":
			print(await flecs.setPaused(false));
			break;
		case "toggle-pause":
			print(await flecs.togglePause());
			break;
		case "click":
			print(await flecs.click(arg1));
			break;
		case "list-buttons":
			print(await flecs.listButtons());
			break;
		case "paused":
			print({paused: await flecs.isPaused()});
			break;
		case "find":
			print(await flecs.findComponent(arg1));
			break;
		case "wait":
			print(await flecs.waitReady({component: arg1, timeoutMs: arg2 ? Number(arg2) : undefined}));
			break;
		default:
			console.log(
				"Usage: node flecs-api.js <query|get|entity|add|set|remove|toggle|switch-scene|scenes|list-scenes|\n" +
				"                          click|list-buttons|pause|resume|toggle-pause|paused|\n" +
				"                          override-input|press-keys|restore-input|find|wait> [args] [--host URL]\n" +
				"       [--entity-ids] [--values] [--full-paths] [--compact]\n" +
				"       get <component> [entity] prints one component's value as one line of JSON (the singleton\n" +
				"       when no entity is given, which takes the full path); with an entity, a leaf name will do.\n" +
				"       query --compact prints one line per match: its name, then each term's value with --values.\n" +
				"       switch-scene accepts a scene identity name (e.g. Cube, Title, Tilemap) or a raw #id.\n" +
				"       click accepts a Button name (e.g. PlayButton) or a raw #id (see list-buttons).\n" +
				"       set <component> <json> [entity] sets a value (the singleton when no entity is given).\n" +
				"       find <Leaf> prints a component's full path; wait [Leaf] [ms] polls until the game is up.\n" +
				"       Server: FLECS_HOST, else localhost:FLECS_REST_PORT, else localhost:27760.\n" +
				"Docs:  https://www.flecs.dev/flecs/md_docs_2FlecsRemoteApi.html"
			);
			process.exitCode = verb ? 1 : 0;
	}
}

if (require.main === module) {
	main(process.argv).catch((err) => {
		console.error("flecs-api error:", err.message);
		process.exitCode = 1;
	});
}
