const $ = (selector) => document.querySelector(selector);
const sectionNames = ["Maternelle", "Primaire", "Secondaire"];
const weekdayNames = ["Lun", "Mar", "Mer", "Jeu", "Ven", "Sam", "Dim"];
const weekdayNamesLong = ["Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi", "Dimanche"];

let token = sessionStorage.getItem("authToken") || "";
let planning = { events: [], exceptions: [] };
let scheduleData = { scheduleModes: [], dayModes: [] };
let activeModes = [];
let journalEntries = [];
let hasUnsavedChanges = false;
const selectedModeBySection = {};
const editingModeId = ["", "", ""];

function setAuthenticated(visible) {
  $("#auth").hidden = visible;
  $("#app").hidden = !visible;
  $("#logout").hidden = !visible;
}

function showLogin(message = "") {
  setAuthenticated(false);
  $("#loginForm").hidden = false;
  $("#changePasswordForm").hidden = true;
  $("#authHelp").textContent = message;
  $("#loginError").textContent = "";
  $("#loginPassword").value = "";
  $("#loginPassword").focus();
}

function showPasswordChange() {
  setAuthenticated(false);
  $("#loginForm").hidden = true;
  $("#changePasswordForm").hidden = false;
  $("#passwordError").textContent = "";
  $("#currentPassword").focus();
}

function toast(message) {
  const element = $("#toast");
  element.textContent = message;
  element.classList.add("show");
  setTimeout(() => element.classList.remove("show"), 2600);
}

function updateEditorMeta() {
  const status = $("#scheduleEditorStatus");
  if (status) {
    status.textContent = hasUnsavedChanges
      ? "Modifications non enregistrées"
      : "Planning enregistré";
    status.classList.toggle("is-dirty", hasUnsavedChanges);
  }
  const quotas = $("#scheduleQuotas");
  if (quotas) {
    quotas.textContent =
      `Sonneries ${planning.events.length}/96 · Modes ${scheduleData.scheduleModes.length}/24 · Exceptions ${planning.exceptions.length}/24`;
  }
}

function markUnsaved() {
  hasUnsavedChanges = true;
  updateEditorMeta();
}

function headers() {
  const result = { "Content-Type": "application/json" };
  if (token) result["X-Auth-Token"] = token;
  return result;
}

async function api(path, options = {}) {
  const response = await fetch(path, { ...options, headers: headers() });
  const data = await response.json().catch(() => ({}));
  if (response.status === 401 && path !== "/api/auth/login" &&
      path !== "/api/auth/change-password") {
    token = "";
    sessionStorage.removeItem("authToken");
    showLogin("Votre session a expiré. Connectez-vous de nouveau.");
  }
  if (!response.ok) throw new Error(data.error || "Erreur du serveur");
  return data;
}

async function postJson(path, payload) {
  const response = await fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(payload)
  });
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data.error || "Erreur du serveur");
  return data;
}

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (character) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;"
  })[character]);
}

function modesForSection(section) {
  return scheduleData.scheduleModes.filter((mode) => mode.section === section);
}

function currentEditingMode(section) {
  let mode = modesForSection(section).find((item) =>
    item.id === editingModeId[section]);
  if (!mode) {
    mode = modesForSection(section)[0];
    editingModeId[section] = mode?.id || "";
  }
  return mode;
}

function modeOptions(section, selectedId) {
  return modesForSection(section).map((mode) =>
    `<option value="${escapeHtml(mode.id)}" ${mode.id === selectedId ? "selected" : ""}>${escapeHtml(mode.name)}</option>`
  ).join("");
}

function eventRow(event, index, modeId) {
  const days = Number(event.days ?? 127);
  return `<article class="event-row" data-event-index="${index}" data-mode-id="${escapeHtml(modeId)}">
    <label class="event-enabled"><input data-field="enabled" type="checkbox" ${event.enabled ? "checked" : ""}> Actif</label>
    <label>Heure<input data-field="time" type="time" value="${escapeHtml(event.time || "08:00")}" required></label>
    <label class="event-label">Nom de la sonnerie
      <input data-field="label" type="text" maxlength="24" value="${escapeHtml(event.label || "")}" placeholder="Ex. Récréation">
    </label>
    <label>Motif<select data-field="pattern">
      <option value="0" ${Number(event.pattern) === 0 ? "selected" : ""}>Longue</option>
      <option value="1" ${Number(event.pattern) === 1 ? "selected" : ""}>Courte</option>
      <option value="2" ${Number(event.pattern) === 2 ? "selected" : ""}>Double</option>
    </select></label>
    <label>Mode horaire<select data-field="modeId">
      ${modeOptions(Number(event.section), event.modeId)}
    </select></label>
    <button class="remove" data-action="remove-event" type="button">Supprimer</button>
    <fieldset class="event-days"><legend>Jours</legend>${weekdayNames.map((day, weekday) =>
      `<label title="${weekdayNamesLong[weekday]}"><input data-field="day" type="checkbox" value="${weekday}" ${days & (1 << weekday) ? "checked" : ""}>${day}</label>`
    ).join("")}</fieldset>
  </article>`;
}

function renderModeEditor(section) {
  const modes = modesForSection(section);
  const selectedMode = currentEditingMode(section);
  if (!selectedMode) {
    return `<p class="empty-state">Aucun mode horaire. Créez-en un pour définir ses sonneries.</p>`;
  }
  const events = planning.events
    .map((event, index) => ({ event, index }))
    .filter(({ event }) =>
      Number(event.section) === section && event.modeId === selectedMode.id)
    .sort((left, right) => left.event.time.localeCompare(right.event.time));
  const assignments = weekdayNamesLong.map((day, weekday) => {
    const assigned = scheduleData.dayModes.find((item) =>
      item.section === section && item.weekday === weekday);
    return `<label>${day}<select data-action="assign-day" data-section="${section}" data-weekday="${weekday}">
      ${modeOptions(section, assigned?.modeId || modes[0].id)}
    </select></label>`;
  }).join("");
  return `<div class="mode-customizer">
    <div class="mode-select-row">
      <label>Mode à personnaliser
        <select data-action="select-mode" data-section="${section}">
          ${modeOptions(section, selectedMode.id)}
        </select>
      </label>
      <button class="secondary" data-action="duplicate-mode" data-section="${section}" type="button">Dupliquer</button>
      <button class="remove" data-action="delete-mode" data-section="${section}" type="button">Supprimer</button>
    </div>
    <label>Nom du mode
      <input data-action="rename-mode" data-section="${section}" data-mode-id="${escapeHtml(selectedMode.id)}"
             maxlength="24" value="${escapeHtml(selectedMode.name)}">
    </label>
    <div class="week-editor"><h4>Utiliser ce mode par défaut selon le jour</h4>
      <div class="weekday-assignments">${assignments}</div>
    </div>
    <div class="mode-events">
      <h4>Sonneries de « ${escapeHtml(selectedMode.name)} » <span class="event-count">${events.length}</span></h4>
      <div class="event-list">${events.length
        ? events.map(({ event, index }) => eventRow(event, index, selectedMode.id)).join("")
        : `<p class="empty-state">Aucune sonnerie définie dans ce mode.</p>`}
      </div>
      <button class="secondary" data-action="add-event" data-section="${section}" type="button">Ajouter une sonnerie à ce mode</button>
    </div>
  </div>`;
}

function renderModesEditor() {
  const container = $("#scheduleModeGroups");
  container.replaceChildren();
  sectionNames.forEach((sectionName, section) => {
    const group = document.createElement("details");
    group.className = "schedule-mode-section";
    group.open = section === 0;
    group.innerHTML = `<summary>${sectionName}
        <span class="event-count">${modesForSection(section).length} mode(s)</span>
      </summary>
      <div class="mode-editor-content">${renderModeEditor(section)}</div>
      <button class="secondary add-schedule-mode" data-action="add-mode" data-section="${section}" type="button">
        Créer un mode pour ${sectionName}
      </button>`;
    container.append(group);
  });
  renderExceptions();
  updateEditorMeta();
}

function exceptionModesForSection(section) {
  let modes = modesForSection(section === 255 ? 0 : section);
  if (section === 255) {
    modes = modes.filter((mode) =>
      sectionNames.every((_, index) =>
        modesForSection(index).some((candidate) => candidate.id === mode.id)));
  }
  return modes;
}

function exceptionModeOptions(section, selectedId) {
  return exceptionModesForSection(section).map((mode) =>
    `<option value="${escapeHtml(mode.id)}" ${mode.id === selectedId ? "selected" : ""}>${escapeHtml(mode.name)}</option>`
  ).join("");
}

function renderExceptions() {
  const container = $("#exceptionList");
  if (!container) return;
  container.innerHTML = planning.exceptions.map((exception, index) => {
    const section = Number(exception.section ?? 255);
    return `<article class="exception-row" data-exception-index="${index}">
      <label class="event-enabled"><input data-exception-field="enabled" type="checkbox" ${exception.enabled ? "checked" : ""}> Actif</label>
      <label>Date<input data-exception-field="date" type="date" value="${escapeHtml(exception.date || "")}" required></label>
      <label>Institution
        <select data-exception-field="section">
          <option value="255" ${section === 255 ? "selected" : ""}>Toute l'école</option>
          ${sectionNames.map((name, value) =>
            `<option value="${value}" ${section === value ? "selected" : ""}>${name}</option>`
          ).join("")}
        </select>
      </label>
      <label class="event-enabled"><input data-exception-field="silent" type="checkbox" ${exception.silent ? "checked" : ""}> Journée silencieuse</label>
      <label class="exception-mode" ${exception.silent ? "hidden" : ""}>Mode horaire
        <select data-exception-field="modeId">
          ${exceptionModeOptions(section, exception.modeId)}
        </select>
      </label>
      <button class="remove" data-action="remove-exception" type="button">Supprimer</button>
    </article>`;
  }).join("") || `<p class="empty-state">Aucune exception configurée.</p>`;
}

function makeModeId(section, name) {
  const base = name.normalize("NFD").replace(/[\u0300-\u036f]/g, "")
    .toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "")
    .slice(0, 19) || "mode";
  let candidate = base;
  let suffix = 2;
  while (scheduleData.scheduleModes.some((mode) =>
    mode.section === section && mode.id === candidate)) {
    const ending = `-${suffix++}`;
    candidate = `${base.slice(0, 19 - ending.length)}${ending}`;
  }
  return candidate;
}

function addMode(section) {
  if (scheduleData.scheduleModes.length >= 24) {
    toast("La limite de 24 modes est atteinte.");
    return;
  }
  const name = "Nouveau mode";
  const mode = { section, id: makeModeId(section, name), name };
  scheduleData.scheduleModes.push(mode);
  editingModeId[section] = mode.id;
  markUnsaved();
  renderModesEditor();
}

function duplicateMode(section) {
  const source = currentEditingMode(section);
  if (!source) return;
  if (scheduleData.scheduleModes.length >= 24) {
    toast("La limite de 24 modes est atteinte.");
    return;
  }
  const name = `${source.name} copie`.slice(0, 24);
  const copy = { section, id: makeModeId(section, name), name };
  const sourceEvents = planning.events.filter((event) =>
    Number(event.section) === section && event.modeId === source.id);
  if (planning.events.length + sourceEvents.length > 96) {
    toast("La limite de 96 sonneries serait dépassée.");
    return;
  }
  scheduleData.scheduleModes.push(copy);
  sourceEvents.forEach((event) => planning.events.push({ ...event, modeId: copy.id }));
  editingModeId[section] = copy.id;
  markUnsaved();
  renderModesEditor();
  toast("Mode dupliqué. Enregistrez pour conserver les changements.");
}

function deleteMode(section) {
  const mode = currentEditingMode(section);
  if (!mode) return;
  if (modesForSection(section).length <= 1) {
    toast("Chaque institution doit conserver au moins un mode.");
    return;
  }
  const usedByEvent = planning.events.some((event) =>
    Number(event.section) === section && event.modeId === mode.id);
  const assignedToDay = scheduleData.dayModes.some((item) =>
    item.section === section && item.modeId === mode.id);
  const selectedAsActive = activeModes.some((item, index) =>
    index === section && item.mode === "custom" && item.modeId === mode.id);
  const usedByException = planning.exceptions.some((exception) =>
    exception.enabled && !exception.silent &&
    (Number(exception.section) === section || Number(exception.section) === 255) &&
    exception.modeId === mode.id);
  if (usedByEvent || assignedToDay || selectedAsActive || usedByException) {
    toast("Ce mode est encore utilisé. Réaffectez ses sonneries, ses jours, exceptions et son mode actif avant suppression.");
    return;
  }
  scheduleData.scheduleModes = scheduleData.scheduleModes.filter((item) => item !== mode);
  editingModeId[section] = modesForSection(section)[0]?.id || "";
  markUnsaved();
  renderModesEditor();
}

function addEvent(section) {
  const mode = currentEditingMode(section);
  if (!mode) return;
  if (planning.events.length >= 96) {
    toast("La limite de 96 sonneries est atteinte.");
    return;
  }
  planning.events.push({
    enabled: true, section, days: 127, time: "08:00", label: "",
    modeId: mode.id, pattern: 1
  });
  markUnsaved();
  renderModesEditor();
}

function selectedModeSections() {
  const scope = Number($("#modeScope").value);
  if (scope === 0) {
    return [...document.querySelectorAll(".mode-section-choice:checked")]
      .map((input) => Number(input.value));
  }
  return sectionNames.map((_, index) => index)
    .filter((index) => (scope & (1 << index)) !== 0);
}

function updateModeChoices() {
  const isMultiple = Number($("#modeScope").value) === 0;
  $("#modeSectionChoices").hidden = !isMultiple;
  const sections = selectedModeSections();
  const fields = $("#customModeSelectors");
  fields.replaceChildren();
  for (const section of sections) {
    const label = document.createElement("label");
    label.textContent = sectionNames[section];
    const select = document.createElement("select");
    select.dataset.modeSection = String(section);
    const modes = modesForSection(section);
    modes.forEach((mode) => {
      const option = document.createElement("option");
      option.value = mode.id;
      option.textContent = mode.name;
      select.append(option);
    });
    const current = activeModes[section];
    const preferred = selectedModeBySection[section] ||
      (current?.mode === "custom" ? current.modeId : "");
    if (modes.some((mode) => mode.id === preferred)) select.value = preferred;
    if (modes.length === 0) {
      const option = document.createElement("option");
      option.textContent = "Aucun mode configuré";
      option.value = "";
      select.append(option);
      select.disabled = true;
    }
    label.append(select);
    fields.append(label);
  }
  $("#customModeField").hidden = $("#modeValue").value !== "custom";
}

async function loadPlanning() {
  const [schedule, modes, active] = await Promise.all([
    api("/api/planning"),
    api("/api/modes-horaires"),
    api("/api/mode")
  ]);
  planning = schedule;
  scheduleData = modes;
  activeModes = active.modes || [];
  hasUnsavedChanges = false;
  renderModesEditor();
  updateModeChoices();
}

async function saveSchedule(path, successMessage) {
  for (const mode of scheduleData.scheduleModes) {
    mode.name = mode.name.trim();
    if (!mode.name || Array.from(mode.name).length > 24 ||
        !mode.id || mode.id.length > 19) {
      toast("Chaque mode doit avoir un nom valide de 1 à 24 caractères.");
      return;
    }
  }
  for (const event of planning.events) {
    if (!/^([01]\d|2[0-3]):[0-5]\d$/.test(event.time)) {
      toast("Vérifiez l’heure de chaque sonnerie.");
      return;
    }
    if (Array.from((event.label || "").trim()).length > 24) {
      toast("Un nom de sonnerie dépasse 24 caractères.");
      return;
    }
    event.label = (event.label || "").trim() || `Sonnerie ${event.time}`;
  }
  for (const exception of planning.exceptions) {
    if (!/^\d{4}-\d{2}-\d{2}$/.test(exception.date || "")) {
      toast("Vérifiez la date de chaque exception.");
      return;
    }
    const dateParts = exception.date.split("-").map(Number);
    const parsedDate = new Date(Date.UTC(dateParts[0], dateParts[1] - 1, dateParts[2]));
    if (parsedDate.getUTCFullYear() !== dateParts[0] ||
        parsedDate.getUTCMonth() !== dateParts[1] - 1 ||
        parsedDate.getUTCDate() !== dateParts[2]) {
      toast("Une exception contient une date invalide.");
      return;
    }
    if (exception.enabled && !exception.silent) {
      const validMode = exceptionModesForSection(Number(exception.section))
        .some((mode) => mode.id === exception.modeId);
      if (!validMode) {
        toast("Choisissez un mode horaire valide pour chaque institution ciblée par l’exception.");
        return;
      }
    }
  }
  try {
    await api(path, {
      method: "POST",
      body: JSON.stringify({
        ...planning,
        scheduleModes: scheduleData.scheduleModes,
        dayModes: scheduleData.dayModes
      })
    });
    await loadPlanning();
    toast(successMessage);
  } catch (error) {
    toast(error.message);
  }
}

async function enterApplication() {
  setAuthenticated(true);
  try {
    await loadPlanning();
    await loadStatus();
  } catch (error) {
    toast(error.message);
  }
}

async function checkAuthentication() {
  if (token) {
    try {
      await api("/api/auth/session");
      await enterApplication();
      return;
    } catch {
      token = "";
      sessionStorage.removeItem("authToken");
    }
  }
  try {
    const state = await api("/api/auth/state");
    showLogin(state.forcedChange
      ? "Première connexion : entrez le mot de passe provisoire admin, puis choisissez-en un nouveau."
      : "Connectez-vous pour gérer les modes horaires et les sonneries.");
  } catch (error) {
    showLogin(`Impossible de vérifier l'accès : ${error.message}`);
  }
}

async function loadStatus() {
  const [data, active] = await Promise.all([
    api("/api/etat"),
    api("/api/mode")
  ]);
  activeModes = active.modes || [];
  $("#rtcStatus").textContent = data.rtc ? "RTC connecté" : "RTC absent";
  $("#rtcBatteryWarning").hidden = !data.rtcLowBattery;
  $("#stateGrid").innerHTML = `
    <div><dt>Adresse IP</dt><dd>${escapeHtml(data.ip)}</dd></div>
    <div><dt>Connexion</dt><dd>${data.connected ? "Connecté" : "Point d'accès"}</dd></div>
    <div><dt>RTC</dt><dd>${data.rtc ? "Disponible" : "Absent"}</dd></div>
    ${data.modes.map((mode, index) => {
      const current = activeModes[index] || {};
      const custom = scheduleData.scheduleModes.find((item) =>
        item.section === index && item.id === current.modeId);
      const label = current.mode === "custom" ? custom?.name || "Mode horaire"
        : current.mode === "normal" ? current.modeId
          ? `Auto · ${custom?.name || "planning du jour"}` : "Journée silencieuse"
        : current.mode === "silence" ? "Silence"
          : current.mode === "manuel" ? "Manuel" : "Normal";
      const expiry = Number(current.expiresAt) > 0
        ? `<small>Jusqu’au ${escapeHtml(new Date(Number(current.expiresAt) * 1000).toLocaleString("fr-FR"))}</small>`
        : "";
      return `<div><dt>${sectionNames[index]}</dt><dd>${escapeHtml(label)}${expiry}</dd></div>`;
    }).join("")}
    ${data.nextBell?.available
      ? `<div class="next-bell"><dt>Prochaine sonnerie</dt><dd>${escapeHtml(data.nextBell.label)} · ${escapeHtml(sectionNames[Number(data.nextBell.section)] || "Institution")}<small>${escapeHtml(new Date(data.nextBell.localDateTime).toLocaleString("fr-FR"))}</small></dd></div>`
      : `<div class="next-bell"><dt>Prochaine sonnerie</dt><dd>${data.rtc ? "Aucune prévue" : "RTC indisponible"}</dd></div>`}`;
  await loadRtc();
}

async function loadRtc() {
  const rtc = await api("/api/rtc");
  $("#rtcError").textContent = "";
  if (!rtc.available) {
    $("#rtcDateTime").textContent = "RTC indisponible";
    $("#rtcDifference").textContent = "";
    $("#rtcLastSet").textContent = "Vérifiez le module DS3231 et son câblage.";
    return;
  }
  $("#rtcDateTime").textContent = `Heure RTC : ${rtc.localDateTime.replace("T", " ")}`;
  const browserLocalEpoch = Math.floor(Date.now() / 1000) -
    new Date().getTimezoneOffset() * 60;
  const difference = Math.round(rtc.rtcEpoch - browserLocalEpoch);
  const direction = difference > 0 ? "avance" : difference < 0 ? "retarde" : "est à l’heure";
  const magnitude = Math.abs(difference);
  const amount = magnitude >= 3600
    ? `${Math.floor(magnitude / 3600)} h ${Math.floor((magnitude % 3600) / 60)} min`
    : magnitude >= 60
      ? `${Math.floor(magnitude / 60)} min ${magnitude % 60} s`
      : `${magnitude} s`;
  $("#rtcDifference").textContent =
    `Écart navigateur : le RTC ${direction}${magnitude ? ` de ${amount}` : ""}.`;
  const sources = {
    "web-synchronisation": "synchronisation navigateur",
    "web-manuel": "réglage manuel"
  };
  $("#rtcLastSet").textContent = rtc.hasLastSet
    ? `Dernier réglage (${sources[rtc.lastSetSource] || rtc.lastSetSource}) : ${rtc.lastSetLocalDateTime.replace("T", " ")}`
    : "Aucun réglage RTC effectué depuis le démarrage.";
}

function renderJournal() {
  const filter = $("#journalFilter").value.trim().toLocaleLowerCase("fr");
  const filtered = journalEntries.filter((entry) =>
    entry.toLocaleLowerCase("fr").includes(filter));
  $("#journalEntries").innerHTML = filtered.map((entry) =>
    `<div>${escapeHtml(entry)}</div>`).join("") ||
      `<p class="empty-state">${filter ? "Aucune entrée ne correspond à ce filtre." : "Le journal est vide."}</p>`;
}

async function loadJournal() {
  const data = await api("/api/journal");
  journalEntries = data.entries || [];
  renderJournal();
}

document.querySelectorAll(".tab").forEach((tab) => tab.addEventListener("click", () => {
  document.querySelectorAll(".tab, .view").forEach((element) => element.classList.remove("active"));
  tab.classList.add("active");
  document.getElementById(tab.dataset.view).classList.add("active");
  if (tab.dataset.view === "etat") loadStatus().catch((error) => toast(error.message));
  if (tab.dataset.view === "journal") loadJournal().catch((error) => toast(error.message));
  if (tab.dataset.view === "scheduleModes") renderModesEditor();
}));

$("#scheduleModeGroups").addEventListener("input", (event) => {
  if (event.target.dataset.action !== "rename-mode") return;
  const section = Number(event.target.dataset.section);
  const mode = scheduleData.scheduleModes.find((item) =>
    item.section === section && item.id === event.target.dataset.modeId);
  if (mode) {
    mode.name = event.target.value;
    markUnsaved();
  }
});

$("#scheduleModeGroups").addEventListener("change", (event) => {
  const action = event.target.dataset.action;
  const section = Number(event.target.dataset.section);
  if (action === "select-mode") {
    editingModeId[section] = event.target.value;
    renderModesEditor();
    return;
  }
  if (action === "assign-day") {
    const weekday = Number(event.target.dataset.weekday);
    const assignment = scheduleData.dayModes.find((item) =>
      item.section === section && item.weekday === weekday);
    if (assignment) assignment.modeId = event.target.value;
    else scheduleData.dayModes.push({
      section, weekday, modeId: event.target.value
    });
    markUnsaved();
    return;
  }
  const row = event.target.closest("[data-event-index]");
  if (!row) return;
  const bell = planning.events[Number(row.dataset.eventIndex)];
  const field = event.target.dataset.field;
  if (field === "enabled") bell.enabled = event.target.checked;
  else if (field === "time") bell.time = event.target.value;
  else if (field === "label") bell.label = event.target.value;
  else if (field === "pattern") bell.pattern = Number(event.target.value);
  else if (field === "modeId") {
    bell.modeId = event.target.value;
    renderModesEditor();
  }
  else if (field === "day") {
    const day = Number(event.target.value);
    bell.days = event.target.checked
      ? Number(bell.days || 0) | (1 << day)
      : Number(bell.days || 0) & ~(1 << day);
  }
  markUnsaved();
});

$("#exceptionList").addEventListener("change", (event) => {
  const row = event.target.closest("[data-exception-index]");
  if (!row) return;
  const exception = planning.exceptions[Number(row.dataset.exceptionIndex)];
  const field = event.target.dataset.exceptionField;
  if (field === "enabled") exception.enabled = event.target.checked;
  else if (field === "date") exception.date = event.target.value;
  else if (field === "section") {
    exception.section = Number(event.target.value);
    exception.modeId = exceptionModesForSection(exception.section)[0]?.id || "";
    renderExceptions();
  } else if (field === "silent") {
    exception.silent = event.target.checked;
    renderExceptions();
  } else if (field === "modeId") exception.modeId = event.target.value;
  markUnsaved();
});

$("#scheduleModeGroups").addEventListener("click", (event) => {
  const button = event.target.closest("[data-action]");
  if (!button) return;
  const section = Number(button.dataset.section);
  if (button.dataset.action === "add-mode") addMode(section);
  else if (button.dataset.action === "duplicate-mode") duplicateMode(section);
  else if (button.dataset.action === "delete-mode") deleteMode(section);
  else if (button.dataset.action === "add-event") addEvent(section);
  else if (button.dataset.action === "remove-event") {
    const row = button.closest("[data-event-index]");
    planning.events.splice(Number(row.dataset.eventIndex), 1);
    markUnsaved();
    renderModesEditor();
  }
});

$("#addException").addEventListener("click", () => {
  if (planning.exceptions.length >= 24) {
    toast("La limite de 24 exceptions est atteinte.");
    return;
  }
  const today = new Date();
  const date = `${today.getFullYear()}-${String(today.getMonth() + 1).padStart(2, "0")}-${String(today.getDate()).padStart(2, "0")}`;
  planning.exceptions.push({
    enabled: true, section: 255, date, modeId: "normal", silent: true
  });
  markUnsaved();
  renderExceptions();
});

$("#exceptionList").addEventListener("click", (event) => {
  const button = event.target.closest('[data-action="remove-exception"]');
  if (!button) return;
  const row = button.closest("[data-exception-index]");
  planning.exceptions.splice(Number(row.dataset.exceptionIndex), 1);
  markUnsaved();
  renderExceptions();
});

$("#saveScheduleModes").addEventListener("click", () =>
  saveSchedule("/api/modes-horaires", "Modes horaires enregistrés."));

$("#exportPlanning").addEventListener("click", () => {
  const planningExport = {
    events: planning.events,
    exceptions: planning.exceptions,
    scheduleModes: scheduleData.scheduleModes,
    dayModes: scheduleData.dayModes
  };
  const blob = new Blob([JSON.stringify(planningExport, null, 2)], {
    type: "application/json"
  });
  const url = URL.createObjectURL(blob);
  const link = document.createElement("a");
  link.href = url;
  link.download = "planning-sonneries.json";
  link.click();
  URL.revokeObjectURL(url);
});

$("#importPlanning").addEventListener("change", async (event) => {
  const file = event.target.files[0];
  event.target.value = "";
  if (!file) return;
  try {
    const text = await file.text();
    if (new TextEncoder().encode(text).length > 32768) {
      throw new Error("Le fichier dépasse la limite de 32 Ko.");
    }
    const imported = JSON.parse(text);
    if (!Array.isArray(imported.events) ||
        !Array.isArray(imported.exceptions) ||
        !Array.isArray(imported.scheduleModes) ||
        !Array.isArray(imported.dayModes) ||
        imported.events.length > 96 ||
        imported.exceptions.length > 24 ||
        imported.scheduleModes.length > 24) {
      throw new Error("Le JSON ne correspond pas au format du planning ou dépasse les quotas.");
    }
    planning = {
      events: imported.events,
      exceptions: imported.exceptions
    };
    scheduleData = {
      scheduleModes: imported.scheduleModes,
      dayModes: imported.dayModes
    };
    hasUnsavedChanges = true;
    renderModesEditor();
    updateModeChoices();
    toast("Planning importé. Vérifiez-le puis enregistrez pour l’appliquer.");
  } catch (error) {
    toast(`Import impossible : ${error.message}`);
  }
});

$("#importPlanningButton").addEventListener("click", () =>
  $("#importPlanning").click());

$("#modeForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const sections = selectedModeSections();
  if (sections.length === 0) {
    toast("Sélectionnez au moins une institution.");
    return;
  }
  const scope = sections.reduce((mask, section) => mask | (1 << section), 0);
  const modeIds = [];
  if ($("#modeValue").value === "custom") {
    for (const select of $("#customModeSelectors").querySelectorAll("select")) {
      const section = Number(select.dataset.modeSection);
      if (!select.value) {
        toast(`Aucun mode horaire n'est configuré pour ${sectionNames[section]}.`);
        return;
      }
      selectedModeBySection[section] = select.value;
      modeIds.push({ section, modeId: select.value });
    }
  }
  try {
    await api("/api/mode", {
      method: "POST",
      body: JSON.stringify({
        scope,
        mode: $("#modeValue").value,
        modeId: modeIds[0]?.modeId || "normal",
        modeIds,
        duration: $("#modeDuration").value
      })
    });
    activeModes = (await api("/api/mode")).modes || [];
    await loadStatus();
    toast("Mode appliqué.");
  } catch (error) {
    toast(error.message);
  }
});
$("#modeScope").addEventListener("change", updateModeChoices);
document.querySelectorAll(".mode-section-choice").forEach((input) =>
  input.addEventListener("change", updateModeChoices));
$("#modeValue").addEventListener("change", () => {
  updateModeChoices();
});
$("#customModeSelectors").addEventListener("change", (event) => {
  const select = event.target.closest("[data-mode-section]");
  if (select) selectedModeBySection[Number(select.dataset.modeSection)] = select.value;
});
$("#testBell").addEventListener("click", async () => {
  try {
    const result = await api("/api/test", { method: "POST", body: "{}" });
    toast(result.started ? "Test lancé en simulation, sans relais."
      : "Test non lancé : vérifiez le mode Silence ou une sonnerie en cours.");
  } catch (error) {
    toast(error.message);
  }
});

$("#manualBellScope").addEventListener("change", () => {
  $("#manualBellSectionChoices").hidden =
    Number($("#manualBellScope").value) !== 0;
});

$("#manualBellForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const selectedScope = Number($("#manualBellScope").value);
  const scope = selectedScope === 0
    ? [...document.querySelectorAll(".manual-bell-section-choice:checked")]
      .reduce((mask, input) => mask | (1 << Number(input.value)), 0)
    : selectedScope;
  if (scope < 1 || scope > 7) {
    toast("Sélectionnez au moins une institution.");
    return;
  }
  try {
    await api("/api/sonnerie-manuelle", {
      method: "POST",
      body: JSON.stringify({
        scope,
        pattern: $("#manualBellPattern").value
      })
    });
    toast("Sonnerie manuelle déclenchée.");
  } catch (error) {
    toast(error.message);
  }
});

$("#journalFilter").addEventListener("input", renderJournal);

$("#syncRtc").addEventListener("click", async () => {
  $("#rtcError").textContent = "";
  const browserNow = new Date();
  try {
    await api("/api/rtc/synchroniser", {
      method: "POST",
      body: JSON.stringify({
        utcEpoch: Math.floor(browserNow.getTime() / 1000),
        timezoneOffsetMinutes: -browserNow.getTimezoneOffset()
      })
    });
    await loadRtc();
    toast("Horloge RTC synchronisée avec le navigateur.");
  } catch (error) {
    $("#rtcError").textContent = error.message;
  }
});

$("#manualRtcForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#rtcError").textContent = "";
  const date = $("#rtcDate").value;
  const rawTime = $("#rtcTime").value;
  const time = rawTime.length === 5 ? `${rawTime}:00` : rawTime;
  if (!/^\d{4}-\d{2}-\d{2}$/.test(date) ||
      !/^(?:[01]\d|2[0-3]):[0-5]\d:[0-5]\d$/.test(time)) {
    $("#rtcError").textContent = "Saisissez une date et une heure valides.";
    return;
  }
  try {
    await api("/api/rtc/regler", {
      method: "POST",
      body: JSON.stringify({ date, time })
    });
    await loadRtc();
    toast("Heure RTC réglée.");
  } catch (error) {
    $("#rtcError").textContent = error.message;
  }
});
$("#refreshJournal").addEventListener("click", () =>
  loadJournal().catch((error) => toast(error.message)));

$("#loginForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#loginError").textContent = "";
  try {
    const result = await postJson("/api/auth/login", {
      password: $("#loginPassword").value
    });
    token = result.token;
    sessionStorage.setItem("authToken", token);
    if (result.forcedChange) {
      $("#currentPassword").value = $("#loginPassword").value;
      showPasswordChange();
      return;
    }
    await enterApplication();
  } catch (error) {
    $("#loginError").textContent = error.message;
  }
});

$("#changePasswordForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("#passwordError").textContent = "";
  const newPassword = $("#newPassword").value;
  if (newPassword !== $("#confirmPassword").value) {
    $("#passwordError").textContent = "Les deux nouveaux mots de passe ne correspondent pas.";
    return;
  }
  try {
    const result = await postJson("/api/auth/change-password", {
      currentPassword: $("#currentPassword").value,
      newPassword
    });
    token = result.token;
    sessionStorage.setItem("authToken", token);
    toast("Mot de passe modifié.");
    await enterApplication();
  } catch (error) {
    $("#passwordError").textContent = error.message;
  }
});

$("#logout").addEventListener("click", async () => {
  try {
    await api("/api/auth/logout", { method: "POST", body: "{}" });
  } catch {
    // Le jeton est supprimé localement même si le réseau est indisponible.
  }
  token = "";
  sessionStorage.removeItem("authToken");
  showLogin("Vous êtes déconnecté.");
});

checkAuthentication();
