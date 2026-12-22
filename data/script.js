// One file, no build step beyond gzip. Sections, in order: helpers, signal heads,
// distance sensor, controls, settings dialog, websocket, boot.

const $ = (id) => document.getElementById(id);
// SVG elements have no .hidden property, so everything goes through the attribute.
const show = (el, on) => el.toggleAttribute('hidden', !on);

let cfg = null;          // last /get_config answer
let ped = null;          // last /ped_control answer; stays null on firmware built without the ped signal
let lamp = 'all_off';
let catMode = false;
let lightMode = 'cycle_mode';
let blinkColor = 'none';

// Console version banner: repo, commit, branch (stamped on <body> by tools/build_spiffs.py).
function logVersionBanner() {
    const commit = document.body.dataset.versionCommit;
    const branch = document.body.dataset.versionBranch;
    if (!commit || !branch) return;
    const colour = branch === 'dev' ? '#f97316' : branch === 'staging' ? '#3b82f6' : '#8b5cf6';
    console.log(
        '%c esp32_traffic_light_controler_sim %c ' + commit + ' %c ' + branch + ' ',
        'background:#10b981; color:white; padding:2px 6px; border-radius:3px 0 0 3px;',
        'background:#6b7280; color:white; padding:2px 6px;',
        'background:' + colour + '; color:white; padding:2px 6px; border-radius:0 3px 3px 0;'
    );
}
logVersionBanner();

// ---- helpers ----

function api(path, body) {
    const ctl = new AbortController();
    const timer = setTimeout(() => ctl.abort(), 6000);
    const opt = { signal: ctl.signal };
    if (body) {
        opt.method = 'POST';
        opt.headers = { 'Content-Type': 'application/json' };
        opt.body = JSON.stringify(body);
    }
    return fetch(path, opt)
        .then((r) => {
            if (!r.ok) {
                // Keep the board's own reason ("delay_red must be 1 to 600", "busy") for the message.
                return r.text().then((text) => {
                    const err = new Error(path + ' answered ' + r.status);
                    err.status = r.status;
                    try { err.reason = JSON.parse(text).error; } catch (e) { err.reason = ''; }
                    console.warn(err.message + (err.reason ? ': ' + err.reason : ''));
                    throw err;
                });
            }
            return r;
        })
        .finally(() => clearTimeout(timer));
}

const apiJson = (path, body) => api(path, body).then((r) => r.json());

// Image URLs built here cannot be stamped by tools/bump_spiffs_version.py, so the
// version comes from the config instead. Without it the week-long max-age would keep
// serving old artwork after a SPIFFS update.
const versioned = (url) => url + (cfg && cfg.version_spiffs ? '?v=' + cfg.version_spiffs : '');

// Resolves once the image has settled either way. img.complete is checked first: off a
// fast serve the load event can fire before a listener is attached.
function imageSettled(img) {
    if (img.complete && img.src) return Promise.resolve();
    return new Promise((resolve) => {
        img.addEventListener('load', resolve, { once: true });
        img.addEventListener('error', resolve, { once: true });
    });
}

let toastTimer = null;

function toast(message, isError) {
    const el = $('toast');
    el.textContent = message;
    el.classList.toggle('error', !!isError);
    show(el, true);
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => show(el, false), 3500);
}

// ---- console easter egg ----

function rainbow() {
    const shadows = ['-1px -1px hsl(0,100%,50%)'];
    for (let i = 1; i < 400; i++) {
        shadows.push(Math.trunc(60 * Math.sin(i * Math.PI / 100)) + 'px ' + i + 'px hsl(' +
            +(i * 5.4).toFixed(1) + ',100%,50%)');
    }
    return 'text-shadow: ' + shadows.join(', ') + '; font-size: 40px;';
}

console.log('%cWhy did I bother making this', rainbow());

function timeWasted() {
    console.log('%cWhy did I waste my time making this', rainbow());
    alert('Why did I waste my time making this');
}

// ---- traffic light ----

const LAMPS = ['red', 'yellow', 'green', 'all_on', 'all_off'];
const catUrl = (name) => versioned('img/cat/' + name + '.webp');
let catFailed = false;
let catPreloaded = false;

// The firmware reports cat mode by suffixing the state: "red_cat".
function updateTrafficLight(state) {
    lamp = state.replace(/_cat$/, '');
    renderLight();
}

// Puts all five cat pictures in the browser cache. Needs the config for the version in the URL.
function preloadCatArt() {
    if (catPreloaded || !cfg) return;
    catPreloaded = true;
    LAMPS.forEach((name) => { new Image().src = catUrl(name); });
}

function renderLight() {
    const svg = $('light');
    const img = $('lightCat');
    const useCat = catMode && !catFailed;

    svg.dataset.lamp = lamp;
    svg.setAttribute('aria-label', 'Traffic light: ' + lamp.replace('_', ' '));

    // Before the config lands there is no version to stamp the URL with; boot renders again.
    if (useCat && cfg) {
        const url = catUrl(lamp);
        if (img.getAttribute('src') !== url) img.src = url;
        preloadCatArt(); // the other four too, or blink mode stutters on each first swap
    }
    // Keep the plain light up until the picture has arrived, so the head never goes blank.
    const ready = useCat && cfg && img.complete && img.naturalWidth > 0;
    show(img, ready);
    show(svg, !ready);
}

// ---- pedestrian head ----
// The board reports phase changes only, so the 1Hz flash and the countdown run
// locally - which is also what the real module does: it watches the hot and times
// the digits itself.

const SEGMENTS = {
    0: 'abcdef', 1: 'bc', 2: 'abdeg', 3: 'abcdg', 4: 'bcfg',
    5: 'acdfg', 6: 'acdefg', 7: 'abc', 8: 'abcdefg', 9: 'abcdfg'
};

let pedFlashTimer = null;
let pedCountTimer = null;
let pedZeroTimer = null;
let pedState = 'off';

function setDigits(value) {
    const text = (value === null) ? '  ' : String(value).padStart(2, ' ');
    for (let i = 0; i < 2; i++) {
        const lit = SEGMENTS[text.charAt(i)] || '';
        for (const seg of 'abcdefg') {
            $('d' + i + seg).classList.toggle('on', lit.includes(seg));
        }
    }
}

function setSymbols(hand, man) {
    $('pedHand').classList.toggle('lit-hand', hand);
    $('pedMan').classList.toggle('lit-man', man);
}

function setPedVisual(state) {
    clearInterval(pedFlashTimer);
    clearInterval(pedCountTimer);
    clearTimeout(pedZeroTimer);
    const wasCounting = pedState === 'fdw';
    pedState = state;

    if (state === 'walk') {
        setSymbols(false, true);
        setDigits(null);

    } else if (state === 'fdw') {
        let on = true;
        setSymbols(true, false);
        pedFlashTimer = setInterval(() => {
            on = !on;
            setSymbols(on, false);
        }, 500);

        let count = ped ? ped.fdw : 15;
        setDigits(count);
        pedCountTimer = setInterval(() => {
            count -= 1;
            setDigits(Math.max(count, 0));
            if (count <= 0) clearInterval(pedCountTimer);
        }, 1000);

    } else {
        setSymbols(state === 'dont_walk', false);
        // The countdown and the phase end on the same tick, so without this the last
        // thing shown would be a 1. Land on 0 for a beat, as the real module does.
        if (state === 'dont_walk' && wasCounting) {
            setDigits(0);
            pedZeroTimer = setTimeout(() => setDigits(null), 1000);
        } else {
            setDigits(null);
        }
    }
}

// ---- distance sensor ----

let lastDistance = null;
let lastP = 0;
let wheelRotation = 0;

const clamp01 = (n) => Math.min(Math.max(n, 0), 1);

function fmtFt(value) {
    const n = Number.parseFloat(value);
    return (Number.isNaN(n) || n < 0) ? '--' : Number(n.toFixed(2)) + ' ft'; // 20 ft, 4.5 ft, 4.59 ft
}

function loadCarImages() {
    const imgs = Array.from(document.querySelectorAll('#car img'));
    imgs.forEach((img) => {
        if (!img.src) img.src = img.dataset.src; // already stamped with the version by the build
    });
    return Promise.all(imgs.map(imageSettled));
}

function drawScale() {
    const track = $('track');
    const max = cfg.distance_max;
    track.style.setProperty('--wz', clamp01(1 - cfg.distance_warning / max));
    track.style.setProperty('--dz', clamp01(1 - cfg.distance_danger / max));

    const ticks = $('ticks');
    ticks.textContent = '';
    for (let i = 0; i <= 5; i++) {
        const tick = document.createElement('span');
        tick.textContent = +(max * (1 - i / 5)).toFixed(1);
        tick.style.left = (i * 20) + '%';
        ticks.appendChild(tick);
    }
}

// null means the sensor sees nothing in range: the car parks at max, off the scale.
function setDistance(distance) {
    lastDistance = distance;
    if (!cfg || !cfg.distance_sensor_enabled) return;

    const max = cfg.distance_max;
    const dist = (distance === null) ? max : Math.max(distance, 0);
    let zone = '';
    if (distance !== null && dist <= max) {
        zone = dist <= cfg.distance_danger ? 'danger' : dist <= cfg.distance_warning ? 'warning' : 'clear';
    }

    $('distance_to_wall_display').textContent = (distance === null) ? '--' : dist.toFixed(1);
    $('distanceReadout').dataset.zone = zone;

    const track = $('track');
    const p = clamp01(1 - dist / max);
    track.style.setProperty('--p', p);

    const wheels = document.querySelectorAll('.car-wheel');
    const diameter = wheels[0].offsetWidth;
    if (diameter) {
        wheelRotation += (p - lastP) * track.clientWidth / (Math.PI * diameter) * 360;
        wheels.forEach((w) => { w.style.transform = 'rotate(' + wheelRotation + 'deg)'; });
    }
    lastP = p;
}

// Words first, the number in brackets. Under 100 the sensor's own spec calls the reading
// unreliable; 65535 (or -1 once squeezed into 16 bits) means the receiver is blinded.
function showStrength(s) {
    const dd = $('diag_strength');
    if (s === undefined || s === null) { dd.textContent = '--'; return; }
    if (s < 0 || s >= 65535) { dd.textContent = 'Blinded'; return; } // always 65535, the number adds nothing
    const word = s < 100 ? 'Too weak' : s < 500 ? 'Weak' : s < 2000 ? 'OK' : 'Strong';
    const num = document.createElement('small');
    num.textContent = '(' + s + ')';
    dd.replaceChildren(word + ' ', num);
}

// The band the distance is in, like a gauge. The lamps only follow it while a car is guided in.
function zoneText(p) {
    if (p.state === 'disconnected' || p.state === undefined || !cfg) return '--';
    const d = p.filtered;
    if (d === undefined || d === null || d < 0 || d > cfg.distance_max) return 'Out of range';
    return d <= cfg.distance_danger ? 'Stop' : d <= cfg.distance_warning ? 'Slow' : 'Clear';
}

let lastBaseline = null; // the learned empty-bay distance, once there is one

// What the board is doing, in words that do not claim anything about the bay itself.
const CHIP_LABEL = {
    empty: 'Watching', tracking: 'Detected', guiding: 'Guiding', parked: 'Parked',
    disconnected: 'No sensor', disabled: 'Off',
};

function updateSensorDiagnostics(p) {
    // Nothing on the wire beats whatever the state machine thinks it is doing.
    if (p.connected === false) p = { state: 'disconnected' };
    const state = $('diag_state');
    state.textContent = CHIP_LABEL[p.state] || '--';
    state.dataset.state = p.state || '';

    lastBaseline = p.baseline_valid ? p.baseline : null;
    showStrength(p.strength);
    $('diag_baseline').textContent = p.state === 'disconnected' ? '--'
        : p.baseline_valid ? fmtFt(p.baseline) : 'Measuring...';
    $('diag_zone').textContent = zoneText(p);

}

const queryProximity = () => apiJson('/proximity_control', { action: 'query' }).then(updateSensorDiagnostics);

$('relearnBaseline').addEventListener('click', () => {
    const btn = $('relearnBaseline');
    btn.disabled = true;
    btn.textContent = 'Relearning...';
    apiJson('/proximity_control', { action: 'relearn' })
        .then(updateSensorDiagnostics)
        .catch((err) => toast('Relearn failed - ' + (err.reason || 'controller did not respond'), true))
        .finally(() => {
            btn.disabled = false;
            btn.textContent = 'Relearn baseline';
        });
});

// ---- config and state ----

// The board lists its own pins, so this always matches the firmware it runs.
function renderPinMap(pins) {
    const map = $('pinMap');
    map.replaceChildren(...pins.map(([label, pin]) => {
        const row = document.createElement('div');
        const dt = document.createElement('dt');
        const dd = document.createElement('dd');
        dt.textContent = label;
        dd.textContent = 'GPIO ' + pin;
        row.append(dt, dd);
        return row;
    }));
    show(map.closest('details'), pins.length > 0);
}

function applyConfig(c) {
    cfg = c;
    $('version_number_firmware_label').textContent = 'FW: v' + c.version_firmware;
    $('version_number_spiffs_label').textContent = 'SPIFFS: v' + c.version_spiffs;
    renderPinMap(c.pins || []);

    show($('sensorBlock'), c.distance_sensor_enabled);
    if (!c.distance_sensor_enabled) return Promise.resolve();

    drawScale();
    setDistance(lastDistance);
    queryProximity().catch(() => { });
    return loadCarImages();
}

const loadConfig = () => apiJson('/get_config').then(applyConfig);

function applyState(s) {
    lightMode = s.light_mode;
    catMode = s.theme_mode === 'cat_mode';
    blinkColor = s.blink_color;
    if (s.state) updateTrafficLight(s.state);
    renderLight();
    renderControls();
}

const syncState = () => apiJson('/get_current_state').then(applyState);

// A board built without PED_SIGNAL_ENABLED has no such route; hide the head and its
// settings there rather than showing a dead signal.
function loadPed() {
    return apiJson('/ped_control', { action: 'query' })
        .catch((err) => {
            if (err.status === 404) return null;
            throw err;
        })
        .then((p) => {
            ped = p;
            show($('pedHead'), !!p);
            show($('pedSettings'), !!p);
            $('pedSettings').disabled = !p;
            if (p) setPedVisual(p.ped_state);
        });
}

// ---- controls ----

const modeButtons = Array.from(document.querySelectorAll('[data-mode]'));
const colorButtons = Array.from(document.querySelectorAll('[data-color]'));
const themeSwitch = $('toggleThemeModeSwitch');
const controls = modeButtons.concat(colorButtons, themeSwitch);

function renderControls() {
    modeButtons.forEach((b) => b.setAttribute('aria-pressed', b.dataset.mode === lightMode));
    colorButtons.forEach((b) => b.setAttribute('aria-pressed',
        lightMode === 'blink_mode' && b.dataset.color === blinkColor));
    themeSwitch.checked = catMode;
}

// The toggle routes flip state rather than set it, so a double tap would undo itself.
// Every control ignores clicks until the board has answered and been re-read; only the
// one that was pressed shows it is working.
let commandBusy = false;

function command(path, pressed) {
    if (commandBusy) return;
    commandBusy = true;
    pressed.classList.add('pending');
    controls.forEach((c) => c.setAttribute('aria-busy', 'true'));
    api(path)
        .then(syncState)
        .catch((err) => {
            renderControls();
            toast(err.reason || 'Controller did not respond', true);
        })
        .finally(() => {
            commandBusy = false;
            pressed.classList.remove('pending');
            controls.forEach((c) => c.removeAttribute('aria-busy'));
        });
}

modeButtons.forEach((b) => b.addEventListener('click', () => {
    if (b.dataset.mode !== lightMode) command('/toggle_light_mode', b);
}));

colorButtons.forEach((b) => b.addEventListener('click', () => command('/blink_mode?color=' + b.dataset.color, b)));

// A checkbox flips before any handler runs, so refuse the click itself while busy.
themeSwitch.addEventListener('click', (event) => { if (commandBusy) event.preventDefault(); });
themeSwitch.addEventListener('change', () => {
    catFailed = false; // give the pictures another chance each time cat mode is switched
    command('/toggle_theme_mode', themeSwitch);
});

$('pageTitle').addEventListener('click', timeWasted);
$('light').addEventListener('click', timeWasted);
$('lightCat').addEventListener('click', timeWasted);
$('lightCat').addEventListener('load', renderLight);
$('lightCat').addEventListener('error', () => {
    // Never leave a broken image where the signal should be.
    catFailed = true;
    renderLight();
});

// ---- settings dialog ----

const dialog = $('settings');
const form = $('setConfigForm');
const fieldsets = Array.from(form.querySelectorAll('fieldset'));
const DISTANCE_IDS = ['distance_danger', 'distance_warning', 'distance_max', 'approach_min'];
let settingsBusy = false;

// While loading or saving, nothing may dismiss the dialog or edit the form.
function setSettingsBusy(message) {
    settingsBusy = !!message;
    $('settingsStatus').textContent = message || '';
    show($('settingsStatus'), settingsBusy);
    fieldsets.forEach((f) => { f.disabled = settingsBusy || (f.id === 'pedSettings' && !ped); });
    ['setConfig', 'cancelSettings', 'closeSettings'].forEach((id) => { $(id).disabled = settingsBusy; });
}

function settingsError(message) {
    $('settingsError').textContent = message || '';
    show($('settingsError'), !!message);
}

function toggleDistanceSensorInputs() {
    const sw = $('toggle_distance_sensor_switch');
    const on = sw.checked;
    show($('distanceSettings'), on);
    // Disabled inputs are skipped by validation, which a hidden invalid field would block.
    DISTANCE_IDS.forEach((id) => { $(id).disabled = !on; });

    // Older firmware reports neither; treat that as built in and connected.
    const built = !cfg || cfg.distance_sensor_built !== false;
    const connected = built && (!cfg || cfg.distance_sensor_connected !== false);
    // Switching it off is always allowed. Switching it on with nothing attached is not.
    sw.disabled = !connected && !on;
    const hint = $('sensorHint');
    hint.textContent = connected ? ''
        : !built ? 'Not available in this firmware.'
        : on ? 'No sensor detected - check the wiring. It picks up again when the sensor answers.'
        : 'No sensor detected - check the wiring.';
    show(hint, !connected);
}

// With the light, the only ped number that can clash with the light is the countdown:
// the walk symbol simply gets whatever the light has left over. So the countdown is
// capped at the light's length, and nothing ever has to be stretched or skipped.
const PED_MODE_HINTS = {
    own: 'The crossing repeats on its own timer and ignores the traffic light.',
    light: 'The crossing runs during the light you pick: walk symbol first, then the countdown, ending as the light changes.'
};
const FDW_MIN = 3;
const FDW_MAX = 99;

// A value the form lowered by itself remembers what it was, so it can be put back the
// moment the cap no longer bites.
function releaseAuto(input, restore) {
    if (restore && input.dataset.before !== undefined) input.value = input.dataset.before;
    delete input.dataset.before;
    input.classList.remove('auto');
}

function updatePhaseTotal(event) {
    const el = $('pedPhaseTotal');
    const num = (id) => Number.parseInt($(id).value, 10) || 0;
    const mode = $('ped_mode').value;
    const countdown = $('ped_fdw');

    // Start from what the user set, then cap again below only if it is still called
    // for. A field being typed in is the user's own value from here on, so it is
    // released without being put back - and never rewritten under the cursor.
    const typed = (event && event.type === 'input') ? event.target : null;
    releaseAuto(countdown, countdown !== typed);

    show($('pedPhaseField'), mode === 'light');
    show($('pedWalkField'), mode === 'own');
    show($('pedDwField'), mode === 'own');
    show($('pedDelayField'), mode === 'light');
    // Hidden fields keep the value they loaded with; disabled only so validation skips them.
    $('ped_walk').disabled = mode !== 'own';
    $('ped_dw').disabled = mode !== 'own';
    $('ped_delay').disabled = mode !== 'light';
    $('pedModeHint').textContent = PED_MODE_HINTS[mode];
    el.classList.remove('held');
    countdown.max = FDW_MAX;

    const fdw = num('ped_fdw');

    if (mode === 'own') {
        $('pedFdwHint').textContent = 'seconds the hand flashes';
        el.textContent = 'Repeats every ' + (num('ped_walk') + fdw + num('ped_dw')) + 's: walk ' +
            num('ped_walk') + 's, countdown ' + fdw + 's, solid hand ' + num('ped_dw') + 's.';
        return;
    }

    const which = $('ped_chain_phase').value;
    const wait = num('ped_delay');
    // What the crossing has to fit in: the light, less the wait at the top of it.
    const light = num(which === 'green' ? 'delay_green' : 'delay_red') - wait;
    const room = wait ? 'what is left of the ' + which + ' after the wait' : 'the length of the ' + which;
    $('pedFdwHint').textContent = 'seconds the hand flashes; at most ' + Math.max(light, 0) + 's';

    if (light < FDW_MIN) {
        el.textContent = 'Crossing skipped: ' + room + ' is shorter than the shortest countdown (' + FDW_MIN + 's).';
        el.classList.add('held');
        return;
    }

    countdown.max = light;
    if (fdw > light) {
        el.classList.add('held');
        if (typed === countdown) {
            el.textContent = 'The countdown can be at most ' + light + 's, ' + room + '.';
            return;
        }
        el.textContent = 'Countdown lowered from ' + fdw + 's to ' + light + 's, ' + room + '.';
        countdown.dataset.before = fdw;
        countdown.value = light;
        countdown.classList.add('auto');
        return;
    }

    el.textContent = 'On ' + which + ': ' + (wait ? 'wait ' + wait + 's, ' : '') +
        (light > fdw ? 'walk ' + (light - fdw) + 's, countdown ' + fdw + 's.'
            : 'countdown ' + fdw + 's for the ' + (wait ? 'rest of the' : 'whole') + ' light, no walk symbol.') +
        ' Then solid hand until the next ' + which + '.';
}

// Where the lights take over: a car is first picked up at the green zone, or 2 ft inside the
// empty bay if that is nearer, and has to close the approach distance from there.
function updateApproachHint() {
    const green = Number($('distance_max').value);
    const approach = Number($('approach_min').value);
    const start = lastBaseline === null ? green : Math.min(green, lastBaseline - 2);
    const at = start - approach;
    $('approachHint').textContent = 'feet a car must close before the lights react'
        + (green > 0 && approach > 0 && at > 0 ? ', so they take over at about ' + Number(at.toFixed(1)) + ' ft' : '');
}

function fillSettings() {
    releaseAuto($('ped_fdw'));
    ['delay_red', 'delay_yellow', 'delay_green'].concat(DISTANCE_IDS)
        .forEach((id) => { $(id).value = cfg[id]; });
    $('toggle_distance_sensor_switch').checked = cfg.distance_sensor_enabled;
    toggleDistanceSensorInputs();
    // Firmware from before the setting always ran without one; it defaults to on.
    $('lamp_test').checked = cfg.lamp_test !== false;

    if (ped) {
        $('ped_walk').value = ped.walk;
        $('ped_fdw').value = ped.fdw;
        $('ped_dw').value = ped.dw;
        $('ped_delay').value = ped.delay || 0;
        $('ped_mode').value = ped.chained ? 'light' : 'own';
        $('ped_chain_phase').value = ped.chain_phase;
    }
    updatePhaseTotal();
    updateApproachHint();
}

function openSettings() {
    settingsError('');
    $('setConfig').hidden = false;
    dialog.showModal();
    document.body.style.overflow = 'hidden';
    setSettingsBusy('Loading settings...');

    // Always re-read: another phone may have changed things since this page loaded.
    Promise.all([loadConfig(), loadPed()])
        .then(() => {
            setSettingsBusy(null);
            fillSettings();
        })
        .catch(() => {
            setSettingsBusy(null);
            fieldsets.forEach((f) => { f.disabled = true; });
            $('setConfig').hidden = true;
            settingsError('Could not load the settings - the controller did not respond. Close and try again.');
        });
}

function closeSettings() {
    if (!settingsBusy) dialog.close();
}

function validateSettings() {
    const danger = $('distance_danger');
    const warning = $('distance_warning');
    const approach = $('approach_min');
    warning.setCustomValidity('');
    danger.setCustomValidity('');
    approach.setCustomValidity('');

    if ($('toggle_distance_sensor_switch').checked) {
        if (Number(warning.value) >= Number($('distance_max').value)) {
            warning.setCustomValidity('The yellow zone must be smaller than the green zone.');
        }
        if (Number(danger.value) >= Number(warning.value)) {
            danger.setCustomValidity('The red zone must be smaller than the yellow zone.');
        }
        // A car is first seen at the green zone, so it has to be able to close this much.
        if (Number(approach.value) >= Number($('distance_max').value)) {
            approach.setCustomValidity('The approach must be smaller than the green zone.');
        }
    }
    return form.reportValidity();
}

function saveSettings(event) {
    event.preventDefault();
    if (settingsBusy || !validateSettings()) return;

    const num = (id) => Number($(id).value);
    const sensorOn = $('toggle_distance_sensor_switch').checked;
    // With the sensor off its fields are hidden, so the stored zones are sent back unchanged.
    const zone = (id) => (sensorOn ? num(id) : cfg[id]);

    const config = {
        action: 'set_config',
        delay_red: num('delay_red'),
        delay_yellow: num('delay_yellow'),
        delay_green: num('delay_green'),
        lamp_test: $('lamp_test').checked,
        distance_sensor_enabled: sensorOn,
        distance_max: zone('distance_max'),
        distance_warning: zone('distance_warning'),
        distance_danger: zone('distance_danger'),
        approach_min: zone('approach_min')
    };
    const pedConfig = ped && {
        action: 'set_config',
        walk: num('ped_walk'),
        fdw: num('ped_fdw'),
        dw: num('ped_dw'),
        delay: num('ped_delay'),
        chained: $('ped_mode').value === 'light',
        // the light's timing always wins; the form keeps the countdown inside it
        fit: true,
        chain_phase: $('ped_chain_phase').value
    };

    settingsError('');
    setSettingsBusy('Saving...');

    api('/set_config', config)
        .then(() => (pedConfig ? apiJson('/ped_control', pedConfig) : null))
        .then((p) => {
            if (p) ped = p;
            return loadConfig();
        })
        .then(() => {
            setSettingsBusy(null);
            dialog.close();
            toast('Settings saved');
        })
        .catch((err) => {
            setSettingsBusy(null);
            settingsError('Not saved - ' + (err.reason || 'the controller did not respond. Try again.'));
        });
}

$('openSettings').addEventListener('click', openSettings);
$('closeSettings').addEventListener('click', closeSettings);
$('cancelSettings').addEventListener('click', closeSettings);
form.addEventListener('submit', saveSettings);
$('toggle_distance_sensor_switch').addEventListener('change', toggleDistanceSensorInputs);
['distance_max', 'approach_min'].forEach((id) => $(id).addEventListener('input', updateApproachHint));

['ped_walk', 'ped_fdw', 'ped_dw', 'ped_delay', 'ped_mode', 'ped_chain_phase', 'delay_red', 'delay_green']
    .forEach((id) => {
        $(id).addEventListener('input', updatePhaseTotal);
        $(id).addEventListener('change', updatePhaseTotal);
    });

// Escape
dialog.addEventListener('cancel', (event) => {
    if (settingsBusy) event.preventDefault();
});
// A click that lands on the dialog element itself is on the backdrop; the form covers the rest.
// It must also have started there, or a text selection dragged out of an input closes it.
let pressOnBackdrop = false;
dialog.addEventListener('mousedown', (event) => { pressOnBackdrop = event.target === dialog; });
dialog.addEventListener('click', (event) => {
    if (event.target === dialog && pressOnBackdrop) closeSettings();
    pressOnBackdrop = false;
});
dialog.addEventListener('close', () => { document.body.style.overflow = ''; });

// ---- new firmware notice ----

// The phone asks GitHub, not the board: it works whenever the phone has internet, including
// over mobile data while joined to the board's own WiFi. With no internet it stays silent.
const RELEASE_INFO = 'https://raw.githubusercontent.com/VisTechProjectsOrg/esp32_traffic_light_controler_sim/firmware_prod/version.json';

// 0.2.0 > 0.1.41: compare dotted numbers part by part.
function isNewer(candidate, current) {
    const a = String(candidate).split('.').map(Number);
    const b = String(current).split('.').map(Number);
    for (let i = 0; i < Math.max(a.length, b.length); i++) {
        const d = (a[i] || 0) - (b[i] || 0);
        if (d) return d > 0;
    }
    return false;
}

function checkForUpdate() {
    if (!cfg) return;
    const ctl = new AbortController();
    const timer = setTimeout(() => ctl.abort(), 8000);
    fetch(RELEASE_INFO, { cache: 'no-store', signal: ctl.signal })
        .then((r) => (r.ok ? r.json() : null))
        .then((latest) => {
            if (!latest) return;
            const firmware = isNewer(latest.firmware, cfg.version_firmware);
            if (!firmware && !isNewer(latest.spiffs, cfg.version_spiffs)) return;
            // Firmware first; once it is current, the web files can still be behind.
            $('fwUpdateText').textContent = firmware
                ? 'Controller firmware ' + latest.firmware + ' is available.'
                : 'New web files (' + latest.spiffs + ') are available.';
            $('version-update-banner').classList.add('shown');
            $('firmwareUpdateBtn').classList.add('update-available');
        })
        .catch(() => { }) // offline: try again next hour
        .finally(() => clearTimeout(timer));
}

// ---- sensor card info popups ----

const INFO = {
    state: 'Watching: nothing being guided, whatever it sees counts as background. Detected: something new appeared and it is checking that it really comes in. Guiding: the lights show the zones. Parked: the car stopped, lights back to the normal cycle. No sensor: nothing on the wire.',
    baseline: 'What the sensor sees with nothing there, like the back wall or the open door. Something has to be 2 ft closer than this to count. It is measured over about 10 seconds after power-up or a relearn, so keep the bay clear then. Relearn after moving something permanent in front of the sensor.',
    strength: 'How much of the laser comes back. Strong or OK is fine. Weak is a dark or distant target. Too weak readings are ignored, and Blinded means a shiny surface is reflecting straight back.',
    zone: 'Which band the distance is in: Clear (green), Slow (yellow), Stop (red), or Out of range past the green zone. The lights only follow it while a car is being guided in.',
    temp: "The sensor chip's own temperature, which runs well above the air. The sensor is rated for air from -10 to 60 C.",
};
const infoPop = $('infoPop');
let infoFor = null;   // the (i) button the popup belongs to
let infoPinned = false;

function openInfo(btn, pinned) {
    const item = btn.closest('div');
    infoPop.textContent = INFO[btn.dataset.info];
    infoPop.style.top = (item.offsetTop + item.offsetHeight + 6) + 'px';
    infoFor = btn;
    infoPinned = pinned;
    document.querySelectorAll('.info[aria-expanded]').forEach((b) => b.removeAttribute('aria-expanded'));
    btn.setAttribute('aria-expanded', 'true');
    btn.setAttribute('aria-describedby', 'infoPop');
    infoPop.classList.add('open');
}

function closeInfo() {
    if (!infoFor) return;
    infoFor.removeAttribute('aria-expanded');
    infoFor.removeAttribute('aria-describedby');
    infoFor = null;
    infoPinned = false;
    infoPop.classList.remove('open');
}

const canHover = window.matchMedia('(hover: hover)').matches;
document.querySelectorAll('.info').forEach((btn) => {
    btn.addEventListener('click', (event) => {
        event.stopPropagation();
        if (infoFor === btn && infoPinned) closeInfo();
        else openInfo(btn, true);
    });
    if (canHover) {
        btn.addEventListener('mouseenter', () => { if (!infoPinned) openInfo(btn, false); });
        btn.addEventListener('mouseleave', () => { if (!infoPinned) closeInfo(); });
    }
});
document.addEventListener('click', (event) => {
    if (infoFor && !infoPop.contains(event.target)) closeInfo();
});
document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && infoFor) closeInfo();
});

// ---- websocket ----

let wasLost = false;

function onMessage(data) {
    let known = false;

    if (data.light_mode) {
        lightMode = data.light_mode;
        renderControls();
        known = true;
    }
    if (data.theme_mode) {
        catMode = data.theme_mode === 'cat_mode';
        renderLight();
        renderControls();
        known = true;
    }
    if (data.blink_color) {
        blinkColor = data.blink_color;
        renderControls();
        known = true;
    }
    if (data.state) {
        updateTrafficLight(data.state);
        known = true;
    }
    if (data.ped_state) {
        setPedVisual(data.ped_state);
        known = true;
    }
    if (data.proximity) {
        updateSensorDiagnostics(data.proximity);
        known = true;
    }
    if (data.proximity_baseline !== undefined) {
        $('diag_baseline').textContent = fmtFt(data.proximity_baseline);
        known = true;
    }
    if (data.sensor_disconnected !== undefined) {
        if (cfg) cfg.distance_sensor_connected = !data.sensor_disconnected;
        if (data.sensor_disconnected) updateSensorDiagnostics({ state: 'disconnected' });
        // Re-read the config: on a fresh install the board switches the sensor on by itself.
        else loadConfig().catch(() => { });
        if (dialog.open && !settingsBusy) toggleDistanceSensorInputs();
        known = true;
    }
    if (data.distance !== undefined) {
        // null is a real value here: nothing in range
        setDistance(data.distance === null ? null : Number.parseFloat(data.distance));
        if (data.sensor_temp !== undefined) $('diag_temp').textContent = data.sensor_temp + ' C';
        known = true;
    }

    if (!known) console.error('Unknown data received:', data);
}

function connect() {
    const ws = new WebSocket('ws://' + window.location.host + '/ws');

    ws.onopen = () => {
        show($('reconnectPopup'), false);
        if (!wasLost) return;
        wasLost = false;

        // The board has probably rebooted. If that was a SPIFFS update, this page is
        // stale, so take the new one; otherwise just catch up on what was missed.
        const before = cfg && cfg.version_spiffs;
        Promise.all([loadConfig(), syncState(), loadPed()])
            .then(() => { if (before && cfg.version_spiffs !== before) window.location.reload(); })
            .catch(() => { });
    };

    ws.onmessage = (event) => {
        let data;
        try {
            data = JSON.parse(event.data);
        } catch (e) {
            console.error('Unknown data received:', event.data);
            return;
        }
        onMessage(data);
    };

    // A board that reboots never closes the socket, and a browser with nothing to send
    // never finds out. The firmware ignores incoming text, so this exists only to make
    // the dead connection fail fast.
    const heartbeat = setInterval(() => {
        if (ws.readyState === WebSocket.OPEN) ws.send('ping');
    }, 5000);

    ws.onclose = () => {
        clearInterval(heartbeat);
        wasLost = true;
        show($('reconnectPopup'), true);
        setTimeout(connect, 2000);
    };
}

$('refreshButton').addEventListener('click', () => window.location.reload());

// Opening the socket already clears the OTA flag on the board; this covers coming back
// to a tab that was left open while the OTA page was used in another.
document.addEventListener('visibilitychange', () => {
    if (!document.hidden) fetch('/reset_ota_state', { method: 'POST' }).catch(() => { });
});

// ---- boot ----
// Hold the splash until the first config and state have landed and the artwork they
// call for has loaded, so nothing fills in or swaps in front of the user. The timeout
// means an unreachable controller can never strand anyone on the splash.

(function boot() {
    const splash = $('bootSplash');
    let finished = false;

    function dismiss(message) {
        if (finished) return;
        finished = true;
        if (message) toast(message, true);
        splash.classList.add('boot-done');
        setTimeout(() => show(splash, false), 400);
    }

    setTimeout(() => dismiss('Controller slow to respond - loading anyway'), 8000);

    setPedVisual('off');
    renderControls();
    connect();

    Promise.all([loadConfig(), loadPed()])
        // state last: a cat-mode image URL needs the version from the config
        .then(syncState)
        .then(() => (catMode ? imageSettled($('lightCat')) : null))
        .then(() => {
            dismiss();
            // Once the page has settled, fetch the cat pictures so the first switch is instant.
            const idle = window.requestIdleCallback || ((fn) => setTimeout(fn, 2000));
            idle(preloadCatArt, { timeout: 5000 });
            setTimeout(checkForUpdate, 3000);
            setInterval(checkForUpdate, 60 * 60 * 1000);
        }, () => dismiss('Could not reach the controller'));
})();
