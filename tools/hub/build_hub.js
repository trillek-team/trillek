/**
 * Builds the hub in a running game, the way a Player would, and keeps the result as the shipped Seed.
 *
 *   node tools/hub/build_hub.js [--watch] [--minutes <n>] [--config Release|Debug]
 *   node tools/hub/build_hub.js --decor
 *
 * --decor takes no game: it puts decor.json's and the other plans' Parts and Wires on the recording's shell, under the
 * Seed's pose, and writes the Seed again.
 *
 * It starts a Client on an empty world, flies its Avatar (gravity off) from stand to stand and places every Part of
 * hub_build.json through the game's own Commands, over the Flecs REST API. Once every Part is there it ends the game
 * and writes the Structure from the game's save to assets/seeds/hub.json.
 *
 * --watch runs it on a Dedicated Server with a second Client for you, whose Avatar flies too: walk where you look, up or
 * down. It waits for Enter before the build, so you can frame a recording, and again before it ends.
 * --minutes spreads the build over that long. Without it the build runs as fast as the Server takes it.
 * FLECS_REST_PORT moves the ports: the Client's, then +1 the Dedicated Server's and +3 the second Client's.
 * See README.md beside this file.
 */

"use strict";

const fs = require("fs");
const os = require("os");
const path = require("path");
const readline = require("readline");
const {spawn} = require("child_process");
const {connect} = require("../flecs-api");

const REPO = path.resolve(__dirname, "../..");
const RECORDING = path.join(__dirname, "hub_build.json");
const SEED = path.join(REPO, "assets/seeds/hub.json");
const DECOR = path.join(__dirname, "decor.json");
const LIGHTS = path.join(__dirname, "lights.json");
const STAIRS = path.join(__dirname, "stairs.json");
const PLATFORMS = path.join(__dirname, "platforms.json");
const AIRLOCKS = path.join(__dirname, "airlocks.json");

// The Integrated Server's world serves this many ports above its Client's (apps/client/main.cpp).
const INTEGRATED_PORT_OFFSET = 2;
// As tools/launch-session.ps1 lays the ports out.
const DEDICATED_PORT_OFFSET = 1;
const WATCHER_PORT_OFFSET = 3;
const GAME_PORT = 27800;
const EMPTY_SAVE = {version: 1, structures: []};
// The Avatar's eye above its feet, as prefabs/avatar.json has it.
const EYE_HEIGHT = JSON.parse(fs.readFileSync(path.join(REPO, "assets/prefabs/avatar.json"), "utf8")).components
	.interaction_range.eye_height;
// Where the watcher starts, outside the hub, and how fast it climbs looking straight up, in m/s.
const WATCHER_START = {x: -16, y: 14, z: -14};
const WATCHER_CLIMB = 7.5;
// A view nearer level than this, in radians, climbs nothing, so it is easy to fly level.
const WATCHER_LEVEL = 0.1;
// How often refused Parts are sent again, and for how long: a watcher may be in the way.
const RETRY_MS = 2000;
const GIVE_UP_MS = 60000;

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const vec = ([x, y, z]) => ({x, y, z});
const distance = (a, b) => Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);
const partKey = (part) => `${part.type} ${part.anchor.x},${part.anchor.y},${part.anchor.z} ${part.orientation}`;

function parseArguments(argv) {
	const options = {config: "Release", decor: false, minutes: 0, watch: false};
	for (let i = 0; i < argv.length; ++i) {
		if (argv[i] === "--watch") options.watch = true;
		else if (argv[i] === "--decor") options.decor = true;
		else if (argv[i] === "--minutes" && Number(argv[i + 1]) > 0) options.minutes = Number(argv[++i]);
		else if (argv[i] === "--config" && argv[i + 1]) options.config = argv[++i];
		else throw new Error(`Unknown or incomplete argument ${argv[i]}`);
	}
	return options;
}

function enter(prompt) {
	const terminal = readline.createInterface({input: process.stdin, output: process.stdout});
	return new Promise((resolve) => {
		terminal.on("close", resolve);
		terminal.question(prompt, () => terminal.close());
	});
}

async function until(what, check, timeoutMs = 20000) {
	const deadline = Date.now() + timeoutMs;
	for (;;) {
		const result = await check();
		if (result) return result;
		if (Date.now() > deadline) throw new Error(`Timed out waiting until ${what}`);
		await sleep(30);
	}
}

// One world of the game over REST, with the components the build uses found by their leaf names.
class World {
	constructor(port) {
		this.api = connect(`http://localhost:${port}`);
		this.paths = {};
	}

	async find(leaf) {
		if (!this.paths[leaf]) {
			const found = (await this.api.findComponent(leaf)).filter((p) => p.split(".").pop() === leaf);
			if (found.length !== 1) throw new Error(`${this.api.baseUrl} has ${found.length} components named ${leaf}`);
			this.paths[leaf] = found[0];
		}
		return this.paths[leaf];
	}

	async get(entity, leaf) {
		const got = await this.api.getComponent(leaf, entity);
		return got.error ? null : got.value;
	}

	async set(entity, leaf, value) {
		const result = await this.api.addComponent(entity, await this.find(leaf), JSON.stringify(value));
		if (result && result.error) throw new Error(`Setting ${leaf} on ${entity}: ${result.error}`);
	}

	// The names of the entities with `leaf`.
	async named(leaf) {
		const result = await this.api.query(await this.find(leaf), {});
		return ((result && result.results) || []).map((row) => row.name);
	}
}

// A Client's own Avatar, the same entity name in its world and its Server's, with gravity off.
class Flyer {
	constructor(client, server) {
		this.client = client;
		this.server = server;
		this.eye = {x: 0, y: 0, z: 0};
	}

	async join() {
		await this.client.api.waitReady({component: "PlacePart", timeoutMs: 60000});
		await this.server.api.waitReady({component: "SaveKey", timeoutMs: 60000});
		this.avatar = await until("the Client has its Avatar", async () => (await this.client.named("OwnAvatar"))[0], 60000);
		// A falling Avatar would keep its speed with gravity off, so it lands first.
		for (const world of [this.server, this.client]) {
			await until("the Avatar stands on the ground", async () => {
				const state = await world.get(this.avatar, "CharacterState");
				return state && state.grounded;
			});
		}
		for (const world of [this.server, this.client]) {
			await world.set(this.avatar, "Gravity", {acceleration: {x: 0, y: 0, z: 0}});
		}
	}

	async goTo(feet) {
		await this.server.set(this.avatar, "Transform", {position: feet});
		await until(`the Avatar is at ${JSON.stringify(feet)}`, async () => {
			for (const world of [this.server, this.client]) {
				const transform = await world.get(this.avatar, "Transform");
				if (!transform || distance(transform.position, feet) > 0.5) return false;
			}
			return true;
		});
		this.eye = {x: feet.x, y: feet.y + EYE_HEIGHT, z: feet.z};
	}

	// Turns the view to `point`, which only whoever watches needs: the Server checks range, not the Aim.
	lookAt(point) {
		const [x, y, z] = [point.x - this.eye.x, point.y - this.eye.y, point.z - this.eye.z];
		return this.client.set(this.avatar, "ViewAngles", {yaw: Math.atan2(-x, -z), pitch: Math.atan2(y, Math.hypot(x, z))});
	}

	command(leaf, value) {
		return this.client.set(this.avatar, leaf, value);
	}

	// One step of flying where its Player walks and looks, `seconds` since the last: the game moves it level, and this
	// adds the climb.
	async climb(seconds) {
		const [intent, view, transform] = await Promise.all(
			["MoveIntent", "ViewAngles", "Transform"].map((leaf) => this.client.get(this.avatar, leaf))
		);
		if (!intent || !view || !transform || !intent.axes.y || Math.abs(view.pitch) < WATCHER_LEVEL) return;
		const y = transform.position.y + intent.axes.y * Math.sin(view.pitch) * WATCHER_CLIMB * seconds;
		// Height alone, so neither world's own movement across the level is undone.
		const climbed = {position: {y: Math.max(y, 0.02)}};
		await Promise.all([this.server, this.client].map((world) => world.set(this.avatar, "Transform", climbed)));
	}

	// Climbs as its Player flies until `stopped` says so.
	async fly(stopped) {
		let last = Date.now();
		while (!stopped()) {
			await sleep(30);
			const now = Date.now();
			await this.climb((now - last) / 1000).catch(() => {});
			last = now;
		}
	}
}

// The Structure being built in the Server's world.
class Build {
	constructor(server, builder) {
		this.server = server;
		this.builder = builder;
		this.structure = null;
		// Each Part sent so far, by partKey, and the Command that places it.
		this.sent = new Map();
	}

	async placeRoot(position) {
		await this.builder.lookAt(position);
		await this.builder.command("PlaceRoot", {position, yaw: 0});
		this.structure = await until("the Root Part is placed", async () => (await this.server.named("SaveKey"))[0]);
		this.id = await this.server.get(this.structure, "NetworkId");
		this.sent.set(partKey({type: "root", anchor: vec([0, 0, 0]), orientation: 0}), null);
	}

	async place(step) {
		const command = {
			structure: this.id,
			anchor: vec(step.on),
			face: step.face,
			type: step.type,
			orientation: step.orientation,
			connectionPoint: step.point,
		};
		this.sent.set(partKey({type: step.type, anchor: vec(step.at), orientation: step.orientation}), command);
		await Promise.all([this.builder.lookAt(vec(step.center)), this.builder.command("PlacePart", command)]);
	}

	// Waits until the Server holds every Part sent, sending those it refused again in case an Avatar was in the way.
	async settle() {
		if (!this.structure) return;
		const started = Date.now();
		let retryAt = started + RETRY_MS;
		for (;;) {
			const held = new Set((await this.server.get(this.structure, "PartList")).parts.map(partKey));
			const missing = [...this.sent.keys()].filter((key) => !held.has(key));
			if (!missing.length) return;
			if (Date.now() - started > GIVE_UP_MS) {
				throw new Error(`The Server refused ${missing.length} Parts (its log says why), the first: ${missing[0]}`);
			}
			if (Date.now() > retryAt) {
				console.log(`${missing.length} Parts refused or late, trying again; is an Avatar in the way?`);
				for (const key of missing) await this.builder.command("PlacePart", this.sent.get(key));
				retryAt = Date.now() + RETRY_MS;
			}
			await sleep(100);
		}
	}

	async replay(steps, minutes) {
		const started = Date.now();
		const total = steps.filter((step) => step.type).length;
		for (const step of steps) {
			if (step.stand) {
				await this.settle();
				if (this.structure) console.log(`${this.sent.size} Parts placed`);
				await this.builder.goTo(vec(step.stand));
			} else if (step.root) {
				await this.placeRoot(vec(step.root));
			} else {
				await this.place(step);
				const due = started + ((minutes * 60000) / total) * this.sent.size;
				if (due > Date.now()) await sleep(due - Date.now());
			}
		}
		await this.settle();
		console.log(`${this.sent.size} Parts in ${((Date.now() - started) / 1000).toFixed(1)} s`);
	}
}

// The game's processes, each in a directory of its own for its log, all ended together.
class Processes {
	constructor(directory, config) {
		this.directory = directory;
		this.config = config;
		this.running = [];
	}

	async start(name, app, port, args) {
		if (await connect(`http://localhost:${port}`).request("GET", "/world").then(() => true, () => false)) {
			throw new Error(`Something already serves REST on ${port}; close it or set FLECS_REST_PORT`);
		}
		const exe = path.join(REPO, "build/desktop-test/apps", app, this.config, `trillek_${app.split("_").pop()}.exe`);
		const cwd = path.join(this.directory, name);
		fs.mkdirSync(cwd);
		const child = spawn(exe, args, {cwd, env: {...process.env, FLECS_REST_PORT: String(port)}, stdio: "ignore"});
		child.on("error", (error) => console.error(`${name}: ${error.message}`));
		this.running.push(child);
		return child;
	}

	// Waits for each to exit, so its directory can be deleted.
	async end() {
		const exited = (child) => child.exitCode !== null || child.signalCode !== null;
		for (const child of this.running) if (!exited(child)) child.kill();
		await until("the games end", () => this.running.every(exited));
	}
}

function readSave(savePath) {
	try {
		return JSON.parse(fs.readFileSync(savePath, "utf8"));
	} catch {
		return null;
	}
}

const partCount = (save) => (save && save.structures.length === 1 ? save.structures[0].parts.parts.length : 0);

async function buildAlone(processes, port, savePath, steps, minutes) {
	const child = await processes.start("builder", "client", port, ["--username", "builder", "--save", savePath]);
	const client = new World(port);
	const server = new World(port + INTEGRATED_PORT_OFFSET);
	const builder = new Flyer(client, server);
	await builder.join();
	await new Build(server, builder).replay(steps, minutes);
	// Quitting saves.
	const request = await client.find("QuitRequested");
	await client.api.addComponent(request, request);
	await until("the game quits", () => child.exitCode !== null, 30000);
}

async function buildWatched(processes, port, savePath, steps, minutes) {
	const dedicated = port + DEDICATED_PORT_OFFSET;
	const join = (name) => ["--connect", `localhost:${GAME_PORT}`, "--username", name];
	await processes.start("server", "dedicated_server", dedicated, ["--port", String(GAME_PORT), "--save", savePath]);
	const server = new World(dedicated);
	await server.api.waitReady({component: "SaveKey", timeoutMs: 60000});
	await processes.start("builder", "client", port, join("builder"));
	await processes.start("watcher", "client", port + WATCHER_PORT_OFFSET, join("watcher"));
	const builder = new Flyer(new World(port), server);
	const watcher = new Flyer(new World(port + WATCHER_PORT_OFFSET), server);
	await builder.join();
	await watcher.join();
	await watcher.goTo(WATCHER_START);
	await watcher.lookAt(vec(steps.find((step) => step.root).root));

	let ended = false;
	const flying = watcher.fly(() => ended);
	try {
		await enter("You are watcher. Press Enter here to start the build. ");
		await new Build(server, builder).replay(steps, minutes);
		console.log("Waiting for the Server's next autosave, up to a minute");
		const wanted = steps.filter((step) => !step.stand).length;
		await until("the Server saved the hub", () => partCount(readSave(savePath)) === wanted, 180000);
		await enter("Saved. Press Enter to end the game. ");
	} finally {
		ended = true;
		await flying;
	}
}

const cellKey = (c) => `${c.x},${c.y},${c.z}`;

// Puts decor.json's, stairs.json's, airlocks.json's, platforms.json's and lights.json's Parts, decor.json's and
// airlocks.json's Wires, and airlocks.json's Part states in the Structure: the shell Parts decor.json names (`remove`, by
// Cell, and `remove_boxes`, by corners) and those in an added Part's anchor Cell are taken out for them, and the Parts
// are put in, after the shell. The Wires and Part states are the only ones the Seed has. Applying it twice changes
// nothing.
function applyDecor(structure) {
	const decor = JSON.parse(fs.readFileSync(DECOR, "utf8"));
	const stairs = JSON.parse(fs.readFileSync(STAIRS, "utf8"));
	// `fill_boxes` put one Part type in every Cell of a box, such as a floor.
	const filled = (decor.fill_boxes || []).flatMap(({from, to, type, orientation}) => {
		const cells = [];
		for (let x = from[0]; x <= to[0]; x++) for (let y = from[1]; y <= to[1]; y++) for (let z = from[2]; z <= to[2]; z++) {
			cells.push({anchor: {x, y, z}, orientation: orientation || 0, type});
		}
		return cells;
	});
	const lights = JSON.parse(fs.readFileSync(LIGHTS, "utf8"));
	const platforms = JSON.parse(fs.readFileSync(PLATFORMS, "utf8"));
	const airlocks = JSON.parse(fs.readFileSync(AIRLOCKS, "utf8"));
	const added = [...decor.parts, ...stairs.parts, ...filled, ...airlocks.parts, ...platforms.parts, ...lights.parts];
	const taken = new Set([...decor.remove.map(([x, y, z]) => `${x},${y},${z}`), ...added.map((p) => cellKey(p.anchor))]);
	const inBox = (part) => (decor.remove_boxes || []).some(({from, to}) => {
		const at = [part.anchor.x, part.anchor.y, part.anchor.z];
		return at.every((c, i) => from[i] <= c && c <= to[i]);
	});
	const parts = structure.parts.parts.filter((part) => !taken.has(cellKey(part.anchor)) && !inBox(part));
	structure.parts.parts = parts.concat(added);
	// Where the Structure stands, when the decor reaches below the shell's lowest Cell: its lowest Cell rests on the ground.
	if (decor.origin_y !== undefined) structure.pose.origin.y = decor.origin_y;
	const cell = ([x, y, z]) => ({x, y, z});
	// A Wire's ends are in order, as the game stores it. An Airlock's Wires carry the Slot each Device plugs into.
	const before = (a, b) => a[0] - b[0] || a[1] - b[1] || a[2] - b[2];
	const wire = (ends, slot) => {
		const [a, b] = ends.sort(before);
		return slot === undefined ? {a: cell(a), b: cell(b)} : {a: cell(a), b: cell(b), slot};
	};
	structure.wires = {wires: [
		...decor.wires.map((ends) => wire(ends)),
		...airlocks.wires.map(({device, computer, slot}) => wire([device, computer], slot)),
	]};
	structure.part_states = airlocks.part_states;
}

// The Structure alone, with one Part a line, so a change to the hub reads as one in a diff.
function writeSeed(save) {
	const [structure] = save.structures;
	applyDecor(structure);
	const parts = structure.parts.parts.map((part) => `\t\t\t\t\t${JSON.stringify(part)}`).join(",\n");
	const seed = `{
	"version": ${save.version},
	"next_structure_key": ${save.next_structure_key},
	"structures": [
		{
			"key": ${structure.key},
			"pose": ${JSON.stringify(structure.pose)},
			"wires": ${JSON.stringify(structure.wires)},
			"part_states": ${JSON.stringify(structure.part_states)},
			"parts": {
				"parts": [
${parts}
				]
			}
		}
	]
}
`;
	fs.mkdirSync(path.dirname(SEED), {recursive: true});
	fs.writeFileSync(SEED, seed);
}

async function main() {
	const options = parseArguments(process.argv.slice(2));
	if (options.decor) {
		// Only the plans changed: write the Seed again with no game, from the recording's shell, which is what a build's
		// save holds, so a Part a plan no longer has goes too.
		const seed = JSON.parse(fs.readFileSync(SEED, "utf8"));
		const steps = JSON.parse(fs.readFileSync(RECORDING, "utf8"));
		seed.structures[0].parts.parts = [
			{anchor: {x: 0, y: 0, z: 0}, orientation: 0, type: "root"},
			...steps.filter((step) => step.type).map(({at: [x, y, z], orientation, type}) => ({anchor: {x, y, z}, orientation, type})),
		];
		writeSeed(seed);
		console.log(`Wrote ${path.relative(REPO, SEED)}`);
		return;
	}
	const port = Number(process.env.FLECS_REST_PORT || 27760);
	const steps = JSON.parse(fs.readFileSync(RECORDING, "utf8"));
	const directory = fs.mkdtempSync(path.join(os.tmpdir(), "trillek-hub-build-"));
	const savePath = path.join(directory, "save.json");
	// A save that exists, however empty, keeps the Seed out of the world.
	fs.writeFileSync(savePath, JSON.stringify(EMPTY_SAVE));
	console.log(`Building in ${directory}, whose logs and save stay if it fails`);

	const processes = new Processes(directory, options.config);
	try {
		await (options.watch ? buildWatched : buildAlone)(processes, port, savePath, steps, options.minutes);
	} finally {
		await processes.end();
	}
	const save = readSave(savePath);
	const wanted = steps.filter((step) => !step.stand).length;
	if (partCount(save) !== wanted) throw new Error(`The save holds ${partCount(save)} Parts of ${wanted}`);
	writeSeed(save);
	console.log(`Wrote ${path.relative(REPO, SEED)}`);
	fs.rmSync(directory, {recursive: true, force: true, maxRetries: 10, retryDelay: 200});
}

main().catch((error) => {
	console.error(error.message);
	process.exitCode = 1;
});
