const $ = (selector) => document.querySelector(selector);
const token = sessionStorage.getItem("authToken") || "";
const sectionNames = ["Maternelle", "Primaire", "Secondaire"];

let planning = { events: [], exceptions: [] };

function toast(message) {
  const element = $("#toast");
  element.textContent = message;
  element.classList.add("show");
  setTimeout(() => element.classList.remove("show"), 2600);
}

function headers() {
  return token ? { "X-Auth-Token": token, "Content-Type": "application/json" }
               : { "Content-Type": "application/json" };
}

async function api(path, options = {}) {
  const response = await fetch(path, { ...options, headers: headers() });
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data.error || "Erreur du serveur");
  return data;
}

function validateTime(value) {
  return /^([01]\d|2[0-3]):[0-5]\d$/.test(value);
}

function renderEvents() {
  const list = $("#events");
  list.replaceChildren();
  planning.events.forEach((event, index) => {
    const row = document.createElement("div");
    row.className = "event-row";
    row.innerHTML = `
      <label>Actif<input type="checkbox" ${event.enabled ? "checked" : ""}></label>
      <label>Section<select>${sectionNames.map((name, section) =>
        `<option value="${section}" ${Number(event.section) === section ? "selected" : ""}>${name}</option>`).join("")}</select></label>
      <label>Heure<input type="time" value="${event.time || "08:00"}"></label>
      <label>Motif<select>
        <option value="0" ${Number(event.pattern) === 0 ? "selected" : ""}>Long</option>
        <option value="1" ${Number(event.pattern) === 1 ? "selected" : ""}>Court</option>
        <option value="2" ${Number(event.pattern) === 2 ? "selected" : ""}>Double</option>
      </select></label>
      <button class="remove" type="button" aria-label="Supprimer">×</button>`;
    const controls = row.querySelectorAll("input, select");
    controls.forEach((control) => control.addEventListener("change", () => {
      planning.events[index].enabled = row.querySelector("input[type=checkbox]").checked;
      planning.events[index].section = Number(row.querySelectorAll("select")[0].value);
      planning.events[index].time = row.querySelector("input[type=time]").value;
      planning.events[index].pattern = Number(row.querySelectorAll("select")[1].value);
      planning.events[index].days = planning.events[index].days || 127;
      planning.events[index].profile = planning.events[index].profile || "normal";
    }));
    row.querySelector(".remove").addEventListener("click", () => {
      planning.events.splice(index, 1);
      renderEvents();
    });
    list.append(row);
  });
}

async function loadPlanning() {
  planning = await api("/api/planning");
  renderEvents();
}

async function loadStatus() {
  const data = await api("/api/etat");
  $("#rtcStatus").textContent = data.rtc ? "RTC connecté" : "RTC absent";
  const names = ["Maternelle", "Primaire", "Secondaire"];
  $("#stateGrid").innerHTML = `
    <div><dt>Adresse IP</dt><dd>${data.ip}</dd></div>
    <div><dt>Connexion</dt><dd>${data.connected ? "Connecté" : "Point d'accès"}</dd></div>
    <div><dt>RTC</dt><dd>${data.rtc ? "Disponible" : "Absent"}</dd></div>
    ${data.modes.map((mode, index) => `<div><dt>${names[index]}</dt><dd>${mode}</dd></div>`).join("")}`;
}

async function loadJournal() {
  const data = await api("/api/journal");
  $("#journalEntries").innerHTML = data.entries.map((entry) =>
    `<div>${entry.replaceAll("&", "&amp;").replaceAll("<", "&lt;")}</div>`).join("");
}

document.querySelectorAll(".tab").forEach((tab) => tab.addEventListener("click", () => {
  document.querySelectorAll(".tab, .view").forEach((element) => element.classList.remove("active"));
  tab.classList.add("active");
  document.getElementById(tab.dataset.view).classList.add("active");
  if (tab.dataset.view === "etat") loadStatus().catch((error) => toast(error.message));
  if (tab.dataset.view === "journal") loadJournal().catch((error) => toast(error.message));
}));

$("#addEvent").addEventListener("click", () => {
  planning.events.push({ enabled: true, section: 0, days: 127, time: "08:00",
                         profile: "normal", pattern: 1 });
  renderEvents();
});

$("#savePlanning").addEventListener("click", async () => {
  for (const event of planning.events) {
    if (!validateTime(event.time)) return toast("Une heure est invalide");
  }
  try {
    await api("/api/planning", { method: "POST", body: JSON.stringify(planning) });
    toast("Planning enregistré");
  } catch (error) { toast(error.message); }
});

$("#exportPlanning").addEventListener("click", () => {
  const blob = new Blob([JSON.stringify(planning, null, 2)], { type: "application/json" });
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = "planning-sonnerie.json";
  link.click();
  URL.revokeObjectURL(link.href);
});

$("#importPlanning").addEventListener("change", async (event) => {
  try {
    planning = JSON.parse(await event.target.files[0].text());
    if (!Array.isArray(planning.events)) throw new Error("Format invalide");
    renderEvents();
    toast("JSON importé");
  } catch (error) { toast(error.message); }
});

$("#modeForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const now = new Date();
  let expiresAt = 0;
  if ($("#modeDuration").value === "today") expiresAt = Math.floor(now.getTime() / 1000) + 86400;
  try {
    await api("/api/mode", {
      method: "POST",
      body: JSON.stringify({
        scope: Number($("#modeScope").value),
        mode: $("#modeValue").value,
        profile: "normal",
        expiresAt
      })
    });
    toast("Mode appliqué");
  } catch (error) { toast(error.message); }
});

$("#testBell").addEventListener("click", async () => {
  try {
    await api("/api/test", { method: "POST", body: "{}" });
    toast("Test lancé en simulation");
  } catch (error) { toast(error.message); }
});
$("#refreshJournal").addEventListener("click", () => loadJournal().catch((error) => toast(error.message)));

loadPlanning().catch((error) => toast(error.message));
