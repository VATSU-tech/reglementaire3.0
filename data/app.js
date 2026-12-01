const $ = (selector) => document.querySelector(selector);
let token = sessionStorage.getItem("authToken") || "";
const sectionNames = ["Maternelle", "Primaire", "Secondaire"];
const weekdayNames = ["Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi", "Dimanche"];

let planning = { events: [], exceptions: [] };
let profileData = { profiles: [], dayProfiles: [] };
let activeModes = [];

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
      : "Connectez-vous pour modifier le planning, les modes ou lancer un test.");
  } catch (error) {
    showLogin(`Impossible de vérifier l'accès : ${error.message}`);
  }
}

function validateTime(value) {
  return /^([01]\d|2[0-3]):[0-5]\d$/.test(value);
}

function escapeHtml(value) {
  return String(value).replace(/[&<>"']/g, (character) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;"
  })[character]);
}

function renderEvents() {
  const list = $("#events");
  list.replaceChildren();
  sectionNames.forEach((sectionName, sectionIndex) => {
    const sectionEvents = planning.events
      .map((event, index) => ({ event, index }))
      .filter(({ event }) => Number(event.section) === sectionIndex)
      .sort((left, right) => left.event.time.localeCompare(right.event.time));

    const group = document.createElement("details");
    group.className = "institution-group";
    group.open = true;
    const heading = document.createElement("summary");
    heading.innerHTML = `<span class="institution-title">${sectionName}</span>
      <span class="event-count">${sectionEvents.length} sonnerie${sectionEvents.length === 1 ? "" : "s"}</span>`;
    group.append(heading);

    const groupList = document.createElement("div");
    groupList.className = "institution-events";
    sectionEvents.forEach(({ event, index }) => {
    const row = document.createElement("div");
    row.className = "event-row";
    row.innerHTML = `
      <label>Actif<input type="checkbox" ${event.enabled ? "checked" : ""}></label>
      <label>Section<select>${sectionNames.map((name, section) =>
        `<option value="${section}" ${Number(event.section) === section ? "selected" : ""}>${name}</option>`).join("")}</select></label>
      <label>Heure<input type="time" value="${escapeHtml(event.time || "08:00")}"></label>
      <label>Libellé<input type="text" maxlength="24" value="${escapeHtml(event.label || "")}" placeholder="Sonnerie ${escapeHtml(event.time || "08:00")}"></label>
      <label>Motif<select>
        <option value="0" ${Number(event.pattern) === 0 ? "selected" : ""}>Long</option>
        <option value="1" ${Number(event.pattern) === 1 ? "selected" : ""}>Court</option>
        <option value="2" ${Number(event.pattern) === 2 ? "selected" : ""}>Double</option>
      </select></label>
      <label>Profil<select>${profileOptions(sectionIndex, event.profile)}</select></label>
      <button class="remove" type="button" aria-label="Supprimer">×</button>`;
    const controls = row.querySelectorAll("input, select");
    controls.forEach((control) => control.addEventListener("change", () => {
      const eventData = planning.events[index];
      const sectionChanged =
        Number(row.querySelectorAll("select")[0].value) !==
        Number(eventData.section);
      const timeChanged =
        row.querySelector("input[type=time]").value !== eventData.time;
      eventData.enabled = row.querySelector("input[type=checkbox]").checked;
      eventData.section = Number(row.querySelectorAll("select")[0].value);
      eventData.time = row.querySelector("input[type=time]").value;
      eventData.label = row.querySelector("input[type=text]").value.trim();
      eventData.pattern = Number(row.querySelectorAll("select")[1].value);
      eventData.days = eventData.days || 127;
      if (sectionChanged) {
        eventData.profile = profileData.profiles.find((profile) =>
          profile.section === eventData.section)?.id || "normal";
      } else {
        eventData.profile = row.querySelectorAll("select")[2].value || "normal";
      }
      if (sectionChanged || timeChanged ||
          control === row.querySelectorAll("select")[2]) renderEvents();
    }));
    row.querySelector(".remove").addEventListener("click", () => {
      planning.events.splice(index, 1);
      renderEvents();
    });
    groupList.append(row);
    });

    const addButton = document.createElement("button");
    addButton.className = "secondary add-institution-event";
    addButton.type = "button";
    addButton.textContent = `Ajouter une sonnerie — ${sectionName}`;
    addButton.addEventListener("click", () => {
      planning.events.push({
        enabled: true,
        section: sectionIndex,
        days: 127,
        time: "08:00",
        label: "",
        profile: "normal",
        pattern: 1
      });
      renderEvents();
    });

    group.append(groupList, addButton);
    list.append(group);
  });
}

function profileOptions(section, selectedId) {
  const profiles = profileData.profiles.filter((profile) => profile.section === section);
  return profiles.map((profile) =>
    `<option value="${escapeHtml(profile.id)}" ${profile.id === selectedId ? "selected" : ""}>${escapeHtml(profile.name)}</option>`
  ).join("");
}

function renderProfiles() {
  const groups = $("#profileGroups");
  groups.replaceChildren();
  sectionNames.forEach((sectionName, section) => {
    const details = document.createElement("details");
    details.className = "profile-section";
    details.open = true;
    const heading = document.createElement("summary");
    heading.textContent = sectionName;
    details.append(heading);

    const institutionProfiles = profileData.profiles.filter((profile) => profile.section === section);
    institutionProfiles.forEach((profile) => {
      const row = document.createElement("div");
      row.className = "profile-row";
      row.innerHTML = `
        <label>Nom du profil
          <input class="profile-name" type="text" maxlength="24" value="${escapeHtml(profile.name)}">
        </label>
        <code>${escapeHtml(profile.id)}</code>
        <button class="secondary duplicate-profile" type="button">Dupliquer</button>
        <button class="remove delete-profile" type="button">Supprimer</button>`;
      row.querySelector(".profile-name").addEventListener("input", (event) => {
        profile.name = event.target.value;
      });
      row.querySelector(".duplicate-profile").addEventListener("click", () => {
        duplicateProfile(profile);
      });
      row.querySelector(".delete-profile").addEventListener("click", () => {
        deleteProfile(profile);
      });
      details.append(row);
    });

    const assignments = document.createElement("div");
    assignments.className = "weekday-assignments";
    weekdayNames.forEach((day, weekday) => {
      const assignment = profileData.dayProfiles.find((item) =>
        item.section === section && item.weekday === weekday);
      const row = document.createElement("label");
      row.innerHTML = `<span>${day}</span><select>${profileOptions(section, assignment?.profile || "")}</select>`;
      row.querySelector("select").addEventListener("change", (event) => {
        setDayProfile(section, weekday, event.target.value);
        renderProfiles();
      });
      assignments.append(row);
    });
    details.append(assignments);

    const addButton = document.createElement("button");
    addButton.className = "secondary add-profile";
    addButton.type = "button";
    addButton.textContent = `Créer un profil — ${sectionName}`;
    addButton.addEventListener("click", () => addProfile(section));
    details.append(addButton);
    groups.append(details);
  });
}

function setDayProfile(section, weekday, profileId) {
  const current = profileData.dayProfiles.find((item) =>
    item.section === section && item.weekday === weekday);
  if (current) current.profile = profileId;
  else profileData.dayProfiles.push({ section, weekday, profile: profileId });
}

function profileIdFromName(name) {
  return name.normalize("NFD").replace(/[\u0300-\u036f]/g, "")
    .toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "")
    .slice(0, 19) || "profil";
}

function uniqueProfileId(section, name) {
  const base = profileIdFromName(name);
  let candidate = base;
  let suffix = 2;
  while (profileData.profiles.some((profile) =>
    profile.section === section && profile.id === candidate)) {
    const ending = `-${suffix++}`;
    candidate = `${base.slice(0, 19 - ending.length)}${ending}`;
  }
  return candidate;
}

function addProfile(section) {
  const name = "Nouveau profil";
  profileData.profiles.push({
    section,
    id: uniqueProfileId(section, name),
    name
  });
  renderProfiles();
  renderEvents();
}

function duplicateProfile(source) {
  const name = `${source.name} copie`.slice(0, 24);
  const id = uniqueProfileId(source.section, name);
  const sourceEvents = planning.events.filter((event) =>
    event.section === source.section && event.profile === source.id);
  if (planning.events.length + sourceEvents.length > 48) {
    return toast("La limite de 48 sonneries serait dépassée.");
  }
  profileData.profiles.push({ section: source.section, id, name });
  sourceEvents.forEach((event) => {
    planning.events.push({ ...event, profile: id });
  });
  renderProfiles();
  renderEvents();
  toast("Profil dupliqué. Enregistrez pour appliquer les changements.");
}

function deleteProfile(profile) {
  const referencedByEvent = planning.events.some((event) =>
    event.section === profile.section && event.profile === profile.id);
  const assignedToDay = profileData.dayProfiles.some((item) =>
    item.section === profile.section && item.profile === profile.id);
  const selectedAsMode = activeModes.some((mode, section) =>
    section === profile.section && mode.mode === "special" && mode.profile === profile.id);
  if (referencedByEvent || assignedToDay || selectedAsMode) {
    return toast("Ce profil est utilisé. Réaffectez ses sonneries, ses jours et son mode actif avant suppression.");
  }
  profileData.profiles = profileData.profiles.filter((item) => item !== profile);
  renderProfiles();
  renderEvents();
}

function updateModeProfiles() {
  const scope = Number($("#modeScope").value);
  const selectedSections = sectionNames
    .map((_, section) => section)
    .filter((section) => (scope & (1 << section)) !== 0);
  const available = profileData.profiles.filter((profile) =>
    selectedSections.every((section) =>
      profileData.profiles.some((candidate) =>
        candidate.section === section && candidate.id === profile.id)));
  const select = $("#modeProfile");
  const previous = select.value;
  select.replaceChildren();
  available.forEach((profile) => {
    const option = document.createElement("option");
    option.value = profile.id;
    option.textContent = profile.name;
    select.append(option);
  });
  if (available.some((profile) => profile.id === previous)) select.value = previous;
}

async function loadPlanning() {
  const [schedule, profiles, modes] = await Promise.all([
    api("/api/planning"),
    api("/api/profils"),
    api("/api/mode")
  ]);
  planning = schedule;
  profileData = profiles;
  activeModes = modes.modes || [];
  renderProfiles();
  renderEvents();
  updateModeProfiles();
  $("#modeProfileField").hidden = $("#modeValue").value !== "special";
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
  $("#rtcDateTime").textContent =
    `Heure RTC : ${rtc.localDateTime.replace("T", " ")}`;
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
  $("#rtcDifference").textContent = `Écart navigateur : le RTC ${direction}${magnitude ? ` de ${amount}` : ""}.`;
  const sources = {
    "web-synchronisation": "synchronisation navigateur",
    "web-manuel": "réglage manuel"
  };
  $("#rtcLastSet").textContent = rtc.hasLastSet
    ? `Dernier réglage (${sources[rtc.lastSetSource] || rtc.lastSetSource}) : ${rtc.lastSetLocalDateTime.replace("T", " ")}`
    : "Aucun réglage RTC effectué depuis le démarrage.";
}

async function loadJournal() {
  const data = await api("/api/journal");
  $("#journalEntries").innerHTML = data.entries.map((entry) =>
    `<div>${escapeHtml(entry)}</div>`).join("");
}

document.querySelectorAll(".tab").forEach((tab) => tab.addEventListener("click", () => {
  document.querySelectorAll(".tab, .view").forEach((element) => element.classList.remove("active"));
  tab.classList.add("active");
  document.getElementById(tab.dataset.view).classList.add("active");
  if (tab.dataset.view === "etat") loadStatus().catch((error) => toast(error.message));
  if (tab.dataset.view === "journal") loadJournal().catch((error) => toast(error.message));
  if (tab.dataset.view === "profiles") renderProfiles();
}));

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

$("#savePlanning").addEventListener("click", async () => {
  for (const event of planning.events) {
    if (!validateTime(event.time)) return toast("Une heure est invalide");
    if (Array.from((event.label || "").trim()).length > 24) {
      return toast("Un libellé dépasse 24 caractères");
    }
    event.label = (event.label || "").trim() || `Sonnerie ${event.time}`;
  }
  try {
    await api("/api/planning", {
      method: "POST",
      body: JSON.stringify({
        ...planning,
        profiles: profileData.profiles,
        dayProfiles: profileData.dayProfiles
      })
    });
    toast("Planning enregistré");
  } catch (error) { toast(error.message); }
});

$("#saveProfiles").addEventListener("click", async () => {
  for (const profile of profileData.profiles) {
    profile.name = profile.name.trim();
    if (!profile.name || Array.from(profile.name).length > 24 ||
        !profile.id || profile.id.length > 19) {
      return toast("Chaque profil doit avoir un nom et un identifiant valides.");
    }
  }
  try {
    await api("/api/profils", {
      method: "POST",
      body: JSON.stringify({
        ...planning,
        profiles: profileData.profiles,
        dayProfiles: profileData.dayProfiles
      })
    });
    toast("Profils et planning enregistrés");
  } catch (error) { toast(error.message); }
});

$("#exportPlanning").addEventListener("click", () => {
  const blob = new Blob([JSON.stringify({
    ...planning,
    profiles: profileData.profiles,
    dayProfiles: profileData.dayProfiles
  }, null, 2)], { type: "application/json" });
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
    if (Array.isArray(planning.profiles)) {
      profileData.profiles = planning.profiles;
    }
    if (Array.isArray(planning.dayProfiles)) {
      profileData.dayProfiles = planning.dayProfiles;
    }
    renderEvents();
    renderProfiles();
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
        profile: $("#modeProfile").value || "normal",
        expiresAt
      })
    });
    activeModes = (await api("/api/mode")).modes || [];
    toast("Mode appliqué");
  } catch (error) { toast(error.message); }
});
$("#modeScope").addEventListener("change", updateModeProfiles);
$("#modeValue").addEventListener("change", () => {
  $("#modeProfileField").hidden = $("#modeValue").value !== "special";
});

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
  const timeValue = $("#rtcTime").value;
  const time = timeValue.length === 5 ? `${timeValue}:00` : timeValue;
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

$("#testBell").addEventListener("click", async () => {
  try {
    await api("/api/test", { method: "POST", body: "{}" });
    toast("Test lancé en simulation");
  } catch (error) { toast(error.message); }
});
$("#refreshJournal").addEventListener("click", () => loadJournal().catch((error) => toast(error.message)));

checkAuthentication();
