// script_firmware_update.js

let uploadInProgress = false;
let latestRelease = null; // GitHub's version.json, once fetched

document.addEventListener("DOMContentLoaded", () => {
    logVersionBanner();

    // Add fade-in effect to the container
    document.querySelectorAll('.container').forEach(el => el.classList.add('fade-in'));

    const dropArea = document.getElementById("drop-area");
    const fileInput = document.getElementById("file_input");
    const progressBar = document.getElementById("progress_bar");
    const progressContainer = document.getElementById("progress_container");
    const statusText = document.getElementById("status");
    const btn_firmware = document.getElementById("githubFirmware");
    const btn_spiffs = document.getElementById("githubSPIFFS");
    const versionInfo = document.getElementById("versionInfo");

    // Fetch device config and GitHub versions (omitted for brevity)
    // …

    // Clear file input on click so selecting the same file re-triggers change event
    fileInput.addEventListener('click', () => {
        fileInput.value = '';
    });

    dropArea.addEventListener("click", () => fileInput.click());

    dropArea.addEventListener("dragover", (e) => {
        e.preventDefault();
        dropArea.classList.add("dragover");
    });

    dropArea.addEventListener("dragleave", () => dropArea.classList.remove("dragover"));

    dropArea.addEventListener("drop", (e) => {
        e.preventDefault();
        dropArea.classList.remove("dragover");
        fileInput.value = ""; // clear prior selection
        const file = e.dataTransfer.files[0];
        handleUpload(file);
    });

    fileInput.addEventListener("change", () => {
        const file = fileInput.files[0];
        handleUpload(file);
    });

    btn_firmware.addEventListener("click", () => {
        fetchAndUploadFromGitHub(
            "https://raw.githubusercontent.com/VisTechProjectsOrg/esp32_traffic_light_controler_sim/firmware_prod/build/firmware.bin",
            "firmware.bin"
        );
    });

    btn_spiffs.addEventListener("click", () => {
        fetchAndUploadFromGitHub(
            "https://raw.githubusercontent.com/VisTechProjectsOrg/esp32_traffic_light_controler_sim/firmware_prod/build/spiffs.bin",
            "spiffs.bin"
        );
    });

    function handleUpload(file) {
        if (uploadInProgress) return;

        // reset UI state every time
        progressContainer.style.display = "block";
        progressBar.style.width = "0%";
        progressBar.classList.remove("error");
        statusText.textContent = "";

        uploadInProgress = true;

        if (!file || !file.name.endsWith(".bin")) {
            statusText.textContent = "❌ Only .BIN files are allowed.";
            uploadInProgress = false;
            fileInput.value = '';
            return;
        }

        if (!["firmware.bin", "spiffs.bin"].includes(file.name)) {
            statusText.innerHTML = `❌ ${file.name} is not a valid file.<br>Must be firmware.bin or spiffs.bin`;
            uploadInProgress = false;
            fileInput.value = '';
            return;
        }

        const isSPIFFS = file.name.toLowerCase().includes("spiffs");
        statusText.textContent = `Uploading ${isSPIFFS ? "SPIFFS" : "Firmware"}...`;

        const xhr = new XMLHttpRequest();
        xhr.open("POST", "/update");

        xhr.upload.onprogress = function (e) {
            const pct = Math.round((e.loaded / e.total) * 100);
            progressBar.style.width = pct + "%";
        };

        xhr.onload = function () {
            uploadInProgress = false;
            progressBar.classList.remove("uploading");
            fileInput.value = '';

            if (xhr.status === 200 && xhr.responseText === "OK") {
                progressBar.style.width = "100%";
                waitForRestart(isSPIFFS);
            } else if (xhr.status === 400 && xhr.responseText === "INVALID_FILE") {
                statusText.textContent = "❌ Invalid file: must be firmware.bin or spiffs.bin";
                progressBar.style.width = "0%";
                progressBar.classList.add("error");
            } else {
                statusText.textContent = "❌ OTA update failed. Please try again.";
                progressBar.style.width = "0%";
                progressBar.classList.add("error");
            }
        };

        xhr.onerror = function () {
            uploadInProgress = false;
            statusText.textContent = "❌ Upload failed (network error)";
            progressBar.style.width = "0%";
            progressBar.classList.add("error");
            fileInput.value = '';
        };

        const form = new FormData();
        form.append("update", file, file.name);
        xhr.send(form);
    }

    function fetchAndUploadFromGitHub(url, name) {
        statusText.textContent = `Fetching ${name} from GitHub...`;
        progressBar.style.width = "0%";
        progressContainer.style.display = "block";

        fetch(url)
            .then(response => {
                if (!response.ok) throw new Error("Failed to fetch " + name);
                return response.blob();
            })
            .then(blob => {
                const file = new File([blob], name, { type: "application/octet-stream" });
                handleUpload(file);
            })
            .catch(err => {
                statusText.textContent = "❌ " + err.message;
                fileInput.value = '';
            });
    }

    // One popup at a time. buttons: [{label, href}] - every button leads somewhere.
    function showModal(type, title, message, buttons) {
        document.querySelectorAll(".modal-backdrop.live").forEach((b) => b.remove());
        const backdrop = document.createElement("div");
        backdrop.classList.add("modal-backdrop", "live");
        const modal = document.createElement("div");
        modal.classList.add("modal-box", type);
        const h = document.createElement("h3");
        h.textContent = title;
        const p = document.createElement("p");
        p.textContent = message;
        modal.append(h, p);
        if (type === "waiting") {
            const spin = document.createElement("div");
            spin.className = "spinner";
            modal.append(spin);
        }
        (buttons || []).forEach((b) => {
            const a = document.createElement("a");
            a.className = "modal-btn" + (b.primary ? " primary" : "");
            a.href = b.href;
            a.textContent = b.label;
            modal.append(a);
        });
        backdrop.append(modal);
        document.body.append(backdrop);
        const first = modal.querySelector("a");
        if (first) first.focus();
    }

    // The board restarts about 3 s after it accepts an update. Wait it out, then ask every
    // 2 s until it answers again, and say so once it does.
    function waitForRestart(wasSPIFFS) {
        showModal("waiting", "Restarting the controller...", "This usually takes 5 to 10 seconds.");
        const started = Date.now();
        const nav = [{ label: "Home page", href: "/", primary: true }, { label: "Back to updates", href: "/update_firmware" }];

        function ask() {
            const ctl = new AbortController();
            const timer = setTimeout(() => ctl.abort(), 1800);
            fetch("/identify", { cache: "no-store", signal: ctl.signal })
                .then((r) => (r.ok ? r.json() : Promise.reject()))
                .then((id) => {
                    // Firmware first, then the web files: if those are still behind, go straight on.
                    if (!wasSPIFFS && latestRelease && id.spiffs !== latestRelease.spiffs) {
                        showModal("success", "Firmware updated",
                            "Next, the web files (" + latestRelease.spiffs + "). Taking you back to the update page...",
                            [{ label: "Update web files", href: "/update_firmware", primary: true }]);
                        setTimeout(() => { location.href = "/update_firmware"; }, 2500);
                        return;
                    }
                    showModal("success", "Update successful",
                        "The controller is back, running firmware " + id.firmware + " with web files " + id.spiffs + ".", nav);
                })
                .catch(() => {
                    if (Date.now() - started > 60000) {
                        showModal("error", "The controller has not come back yet",
                            "It may still be starting, or it came up on a different network.", nav);
                    } else {
                        setTimeout(ask, 2000);
                    }
                })
                .finally(() => clearTimeout(timer));
        }
        setTimeout(ask, 5000);
    }

    fetch("/get_config")
        .then(res => res.json())
        .then(device => {
            const currentFirmware = device.version_firmware || "0.0";
            const currentSPIFFS = device.version_spiffs || "0.0";
            versionInfo.textContent = `Current Firmware: v${currentFirmware}, SPIFFS: v${currentSPIFFS}`;

            console.info("%cCurrent Firmware: " + currentFirmware, 'color: orange;');
            console.info("%cCurrent SPIFFS: "+ currentSPIFFS, 'color: orange;');
            console.info("Fetching version info from GitHub...");


            fetch("https://raw.githubusercontent.com/VisTechProjectsOrg/esp32_traffic_light_controler_sim/firmware_prod/version.json")
                .then(res => res.json())
                .then(github => {
                    latestRelease = github;
                    const githubFirmware = github.firmware || "0.0";
                    const githubSPIFFS = github.spiffs || "0.0";

                    const firmwareNeedsUpdate = currentFirmware !== githubFirmware;
                    const spiffsNeedsUpdate = currentSPIFFS !== githubSPIFFS;

                    if (firmwareNeedsUpdate) {
                        btn_firmware.classList.add("update-available");
                        btn_firmware.disabled = false;
                        btn_firmware.textContent = `Update Firmware to v${githubFirmware}`;
                        console.info('%cGitHub Firmware update available: ' + githubFirmware, 'color: green;');
                    } else {
                        btn_firmware.disabled = true;
                        btn_firmware.textContent = `Firmware is Up-to-Date`;
                        console.info('%cGitHub Firmware is up-to-date: ' + githubFirmware, 'color: green;');
                    }

                    if (spiffsNeedsUpdate) {
                        if (firmwareNeedsUpdate) {
                            btn_spiffs.disabled = true;
                            btn_spiffs.textContent = `Update Firmware first`;
                            btn_spiffs.classList.add("waiting");
                            console.info('%cSPIFFS update available but waiting for firmware', 'color: orange;');
                        } else {
                            btn_spiffs.classList.add("update-available");
                            btn_spiffs.disabled = false;
                            btn_spiffs.textContent = `Update SPIFFS to v${githubSPIFFS}`;
                            console.info('%cGitHub SPIFFS update available: ' + githubSPIFFS, 'color: green;');
                        }
                    } else {
                        btn_spiffs.disabled = true;
                        btn_spiffs.textContent = `SPIFFS is Up-to-Date`;
                        console.info("%cGitHub SPIFFS is up-to-date: " + githubSPIFFS, 'color: green;');
                    }
                })
                .catch(err => {
                    console.error("%cFailed to fetch version info from GitHub:" + err,'color: red;');

                    btn_firmware.textContent = "⚠️ Firmware check failed";
                    btn_spiffs.textContent = "⚠️ SPIFFS check failed";

                    btn_firmware.classList.add("error");
                    btn_spiffs.classList.add("error");

                    btn_firmware.disabled = true;
                    btn_spiffs.disabled = true;
                });
        }).catch(err => {
            console.error("%cFailed to fetch version info from GitHub:" + err,'color: red;');

            btn_firmware.textContent = "⚠️ Firmware check failed";
            btn_spiffs.textContent = "⚠️ SPIFFS check failed";

            btn_firmware.classList.add("error");
            btn_spiffs.classList.add("error");

            btn_firmware.disabled = true;
            btn_spiffs.disabled = true;
        });
});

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
