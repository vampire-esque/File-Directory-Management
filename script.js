const API = "/cgi-bin/filemanager.cgi";
const TOKEN_KEY = "filevault_session_token";
const MAX_FILE_BYTES = 100 * 1024 * 1024;
const MAX_STORAGE_BYTES = 1 * 1024 * 1024 * 1024;
const TEXT_INLINE_LIMIT = 2 * 1024 * 1024;
const IS_MOBILE = window.matchMedia("(max-width: 820px)").matches;
const PETAL_COUNT_AUTH = IS_MOBILE ? 28 : 45;
const PETAL_COUNT_APP = IS_MOBILE ? 24 : 40;

let sessionToken = "";
let currentUser = null;
let files = [];
let allVaultFolders = [];
let currentPath = "";
let preferredTargetFolder = "";
let pendingUploadFolder = "";
let currentPage = "dashboard";
let currentVaultBytes = 0;
let renameTarget = "";
let renameTargetPath = "";
let viewerState = { name: "", folderPath: "", size: 0, isEditable: false };
let imageZoomLevel = 1;
let quotaAlertDismissedAt = 0;

/* Multi-upload queue state */
let activeXHR = null;
let uploadCancelled = false;
let queueEntries = [];

/* ================= LIGHTWEIGHT CHERRY BLOSSOMS ================= */
function populatePetals(containerId, count) {
    const container = document.getElementById(containerId);
    if (!container) return;

    const frag = document.createDocumentFragment();
    container.innerHTML = "";

    for (let i = 0; i < count; i++) {
        const petal = document.createElement("span");
        petal.className = i % 3 === 0 ? "blossom petal-soft" : (i % 4 === 0 ? "blossom petal-deep" : "blossom");

        const leftPct = (i * 73 + (i % 11) * 9.7) % 100;
        const duration = (7.5 + (i % 7) * 1.15).toFixed(2);
        const delay = -((i * 0.85) % 14).toFixed(2);
        const w = 7 + (i % 5) * 1.5;
        const h = Math.max(5, w * 0.7);
        const driftX = (i % 2 === 0 ? 1 : -1) * (24 + (i % 5) * 12);

        petal.style.left = `${leftPct.toFixed(1)}%`;
        petal.style.width = `${w.toFixed(1)}px`;
        petal.style.height = `${h.toFixed(1)}px`;
        petal.style.animationDuration = `${duration}s`;
        petal.style.animationDelay = `${delay}s`;
        petal.style.setProperty("--drift-x", `${driftX}px`);

        frag.appendChild(petal);
    }

    container.appendChild(frag);
}

populatePetals("auth-blossoms", PETAL_COUNT_AUTH);
populatePetals("workspace-blossoms", PETAL_COUNT_APP);

/* ================= IST CLOCK ================= */
function formatIndianClockIST(date = new Date()) {
    const datePart = new Intl.DateTimeFormat("en-IN", {
        timeZone: "Asia/Kolkata",
        day: "2-digit",
        month: "2-digit",
        year: "numeric"
    }).format(date);

    const timePart = new Intl.DateTimeFormat("en-IN", {
        timeZone: "Asia/Kolkata",
        hour: "2-digit",
        minute: "2-digit",
        second: "2-digit",
        hour12: true
    }).format(date).toUpperCase();

    return `${datePart}, ${timePart} IST`;
}

function updateISTClocks() {
    const text = formatIndianClockIST(new Date());
    const authEl = document.getElementById("auth-ist-clock");
    const userEl = document.getElementById("user-ist-clock");
    if (authEl) authEl.textContent = text;
    if (userEl) userEl.textContent = text;
}

setInterval(updateISTClocks, 1000);
updateISTClocks();

/* ================= BOOT LOADER & HELPERS ================= */
function hideBootLoader() {
    const loader = document.getElementById("boot-loader");
    if (loader) loader.classList.add("hidden");
}

function clearLoginInputs() {
    ["login-username", "login-password", "reg-display", "reg-username", "reg-bio", "reg-password"].forEach(id => {
        const el = document.getElementById(id);
        if (el) el.value = "";
    });
}

function toggleMobileMenu(sidebarId) {
    const sidebar = document.getElementById(sidebarId);
    const backdrop = document.getElementById("sidebar-backdrop");
    if (!sidebar) return;
    const isOpen = sidebar.classList.toggle("mobile-open");
    if (backdrop) backdrop.classList.toggle("show", isOpen);
}

function closeMobileMenus() {
    document.querySelectorAll(".sidebar.mobile-open").forEach(el => el.classList.remove("mobile-open"));
    const backdrop = document.getElementById("sidebar-backdrop");
    if (backdrop) backdrop.classList.remove("show");
}

function goToMainDashboard() {
    currentPath = "";
    preferredTargetFolder = "";
    pendingUploadFolder = "";
    switchPage("dashboard");
}

function dismissQuotaAlert() {
    quotaAlertDismissedAt = currentVaultBytes;
    const el = document.getElementById("quota-alert");
    if (el) el.classList.add("hidden");
}

function updateQuotaAlert(totalBytes) {
    const alertBox = document.getElementById("quota-alert");
    const alertText = document.getElementById("quota-alert-text");
    if (!alertBox || !alertText) return;

    const pct = (totalBytes / MAX_STORAGE_BYTES) * 100;
    if (pct >= 80 && totalBytes !== quotaAlertDismissedAt) {
        const level = pct >= 95 ? "Critical (95%+)" : "Warning (80%+)";
        alertBox.classList.toggle("critical", pct >= 95);
        alertText.textContent = `${level}: You have used ${formatSize(totalBytes)} of your 1 GB vault capacity.`;
        alertBox.classList.remove("hidden");
    } else if (pct < 80) {
        alertBox.classList.add("hidden");
    }
}

/* ================= ROUTING ================= */
function setInternalUrl(routeHash, replace = false) {
    const target = routeHash.startsWith("#") ? routeHash : `#${routeHash}`;
    if (window.location.hash === target) return;
    if (replace) history.replaceState({ route: target }, "", target);
    else history.pushState({ route: target }, "", target);
}

function pushModalHistory(modalId) {
    if (!history.state || history.state.modal !== modalId) {
        history.pushState({ modal: modalId, route: window.location.hash }, "", window.location.hash || "#/dashboard");
    }
}

function hasOpenModal() {
    return Boolean(document.querySelector(".modal-overlay.show"));
}

function closeAllModalsSilently() {
    closeModal();
    closeNewFileModal();
    closeUploadModal();
    closeViewerModal();
    closeRenameModal();
    closeDeleteAccountModal();
}

function syncRouteFromUrl() {
    const raw = (window.location.hash || "").replace(/^#\/?/, "");
    if (!currentUser) return false;

    if (!raw || raw === "login") {
        currentPath = "";
        switchPage("dashboard", true);
        setInternalUrl("/dashboard", true);
        return true;
    }

    const parts = raw.split("/").map(decodeURIComponent);
    const page = parts[0];
    if (["dashboard", "explorer", "docs", "code", "media", "other", "account"].includes(page)) {
        currentPath = (page === "explorer" && parts.length > 1) ? parts.slice(1).join("/") : "";
        switchPage(page, true);
        return true;
    }
    return false;
}

window.addEventListener("popstate", () => {
    closeMobileMenus();
    if (hasOpenModal()) closeAllModalsSilently();
    syncRouteFromUrl();
});

window.addEventListener("hashchange", () => {
    closeMobileMenus();
    syncRouteFromUrl();
});

/* ================= API ================= */
async function request(action, data = {}, queryExtra = {}) {
    const qs = new URLSearchParams({
        action,
        path: queryExtra.path !== undefined ? queryExtra.path : currentPath,
        token: sessionToken,
        ...queryExtra
    });

    const headers = { "Content-Type": "application/x-www-form-urlencoded" };
    if (sessionToken) headers["Authorization"] = `Bearer ${sessionToken}`;

    const response = await fetch(`${API}?${qs.toString()}`, {
        method: "POST",
        headers,
        body: new URLSearchParams(data)
    });

    if (!response.ok) throw new Error(`Server error (${response.status})`);

    const result = await response.json();
    if (result.error) {
        const low = result.error.toLowerCase();
        if (action !== "me" && (low.includes("session expired") || low.includes("unauthorized"))) {
            forceToLogin(result.error);
        }
        throw new Error(result.error);
    }
    return result;
}

function buildPreviewUrl(folderPath, filename, asText = false) {
    const params = {
        action: "preview",
        path: folderPath || "",
        filename,
        token: sessionToken
    };
    if (asText) params.asText = "1";
    return `${API}?${new URLSearchParams(params).toString()}`;
}

function buildDownloadUrl(folderPath, filename) {
    const params = {
        action: "download",
        path: folderPath || "",
        filename,
        token: sessionToken
    };
    return `${API}?${new URLSearchParams(params).toString()}`;
}

/* ================= AUTHENTICATION ================= */
function switchAuthMode(mode) {
    const slider = document.getElementById("auth-tab-slider");
    const loginTab = document.getElementById("tab-login");
    const regTab = document.getElementById("tab-register");
    const loginForm = document.getElementById("login-form");
    const regForm = document.getElementById("register-form");

    const isReg = mode === "register";
    if (slider) slider.style.transform = isReg ? "translateX(100%)" : "translateX(0%)";
    loginTab.classList.toggle("active", !isReg);
    regTab.classList.toggle("active", isReg);
    loginForm.classList.toggle("active", !isReg);
    regForm.classList.toggle("active", isReg);
}

function togglePassword(inputId, btn) {
    const input = document.getElementById(inputId);
    const show = input.type === "password";
    input.type = show ? "text" : "password";
    btn.style.color = show ? "var(--iris)" : "";
}

function setBtnLoading(btnId, loading) {
    const btn = document.getElementById(btnId);
    if (!btn) return;
    btn.disabled = loading;
    btn.classList.toggle("loading", loading);
}

function shakeAuthCard() {
    const card = document.getElementById("auth-card");
    if (!card) return;
    card.classList.remove("shake");
    void card.offsetWidth;
    card.classList.add("shake");
}

async function handleLogin(event) {
    event.preventDefault();
    const username = document.getElementById("login-username").value.trim();
    const password = document.getElementById("login-password").value;

    setBtnLoading("login-submit", true);
    try {
        const res = await request("login", { username, password });
        enterWorkspace(res.token, res.user, false);
        showToast(`Signed in as ${res.user.displayName || res.user.username}`);
    } catch (err) {
        shakeAuthCard();
        showToast(err.message);
    } finally {
        setBtnLoading("login-submit", false);
    }
}

async function handleRegister(event) {
    event.preventDefault();
    const displayName = document.getElementById("reg-display").value.trim();
    const username = document.getElementById("reg-username").value.trim();
    const bio = document.getElementById("reg-bio").value.trim();
    const password = document.getElementById("reg-password").value;

    if (password.length < 6) {
        shakeAuthCard();
        return showToast("Password must be at least 6 characters.");
    }

    setBtnLoading("register-submit", true);
    try {
        const res = await request("register", { displayName, username, bio, password });
        enterWorkspace(res.token, res.user, false);
        showToast(`Account created for ${res.user.displayName || res.user.username}`);
    } catch (err) {
        shakeAuthCard();
        showToast(err.message);
    } finally {
        setBtnLoading("register-submit", false);
    }
}

function enterWorkspace(token, user, preserveHash = false) {
    sessionToken = token;
    currentUser = user;
    localStorage.setItem(TOKEN_KEY, token);

    document.getElementById("auth-screen").classList.add("hidden");
    document.getElementById("app-shell").classList.remove("hidden");
    applyUserProfile(user);

    if (!preserveHash || !syncRouteFromUrl()) {
        currentPath = "";
        switchPage("dashboard", false, true);
    }
}

async function handleLogout() {
    closeMobileMenus();
    try {
        if (sessionToken) await request("logout", { token: sessionToken });
    } catch (_) {}

    sessionToken = "";
    currentUser = null;
    files = [];
    allVaultFolders = [];
    currentPath = "";
    preferredTargetFolder = "";
    pendingUploadFolder = "";
    currentVaultBytes = 0;
    localStorage.removeItem(TOKEN_KEY);
    clearLoginInputs();

    document.getElementById("app-shell").classList.add("hidden");
    document.getElementById("auth-screen").classList.remove("hidden");
    setInternalUrl("/login", true);
    showToast("Signed out successfully");
}

function forceToLogin(reason) {
    closeMobileMenus();
    sessionToken = "";
    currentUser = null;
    currentVaultBytes = 0;
    localStorage.removeItem(TOKEN_KEY);
    clearLoginInputs();
    document.getElementById("app-shell").classList.add("hidden");
    document.getElementById("auth-screen").classList.remove("hidden");
    setInternalUrl("/login", true);
    if (reason) showToast(reason);
}

function applyUserProfile(user) {
    const name = user.displayName || user.username;
    document.getElementById("user-display-name").textContent = name;
    document.getElementById("user-handle").textContent = `@${user.username}`;
    document.getElementById("user-avatar").textContent = name.charAt(0).toUpperCase();

    const greeting = document.getElementById("dash-greeting");
    if (greeting) greeting.textContent = `Workspace Summary — ${name}`;

    document.getElementById("acc-username").value = user.username || "";
    document.getElementById("acc-display").value = user.displayName || "";
    document.getElementById("acc-bio").value = user.bio || "";
    document.getElementById("acc-created").textContent = user.createdAt || "—";
    document.getElementById("acc-last-login").textContent = user.lastLogin || "—";
}

async function checkInitialSession() {
    updateISTClocks();
    const saved = localStorage.getItem(TOKEN_KEY);

    if (!saved) {
        hideBootLoader();
        clearLoginInputs();
        document.getElementById("auth-screen").classList.remove("hidden");
        return;
    }

    sessionToken = saved;
    try {
        const res = await request("me");
        enterWorkspace(res.token || saved, res.user, true);
    } catch (_) {
        localStorage.removeItem(TOKEN_KEY);
        sessionToken = "";
        currentUser = null;
        clearLoginInputs();
        document.getElementById("app-shell").classList.add("hidden");
        document.getElementById("auth-screen").classList.remove("hidden");
    } finally {
        hideBootLoader();
    }
}

/* ================= USER WORKSPACE ================= */
function isCategoryView(page) {
    return page === "docs" || page === "code" || page === "media" || page === "other";
}

function extractFolderPaths(items) {
    const set = new Set();
    (items || []).forEach(item => {
        if (item.type === "folder") {
            const p = item.relativePath || (item.folderPath ? `${item.folderPath}/${item.name}` : item.name);
            if (p) set.add(p);
        }
    });
    return Array.from(set).sort((a, b) => a.localeCompare(b));
}

async function refreshFolderIndex() {
    try {
        const res = await request("list", {}, { path: "", recursive: "1" });
        allVaultFolders = extractFolderPaths(res.items || []);
    } catch (_) {}
}

async function loadFiles() {
    try {
        const wantRecursive = currentPage === "dashboard" || (isCategoryView(currentPage) && !currentPath);
        const result = await request("list", {}, {
            path: wantRecursive ? "" : currentPath,
            recursive: wantRecursive ? "1" : "0"
        });
        files = result.items || [];
        if (wantRecursive) {
            allVaultFolders = extractFolderPaths(files);
        } else {
            refreshFolderIndex();
        }

        updateDashboardStats(result.vaultTotalBytes || 0, result.vaultStats || {});
        updateQuotaAlert(Number(result.vaultTotalBytes) || 0);

        if (currentPage === "dashboard") {
            renderDashboardRecent(files);
        } else if (currentPage !== "account") {
            updatePathBar();
            renderCollectionFolders();
            renderFiles();
        }
    } catch (error) {
        const tbody = document.getElementById("file-list");
        if (tbody) tbody.innerHTML = `<tr><td colspan="5" class="empty">Unable to reach server.</td></tr>`;
        showToast(error.message);
    }
}

function updateDashboardStats(vaultTotalBytes, stats) {
    const totalBytes = Number(vaultTotalBytes) || 0;
    currentVaultBytes = totalBytes;
    const formatted = formatSize(totalBytes);
    const remaining = Math.max(0, MAX_STORAGE_BYTES - totalBytes);

    document.getElementById("dash-total-files").textContent = stats.files || 0;
    document.getElementById("dash-total-folders").textContent = stats.folders || 0;
    document.getElementById("dash-storage-used").textContent = formatted;
    document.getElementById("dash-storage-remaining").textContent = formatSize(remaining);

    const rawPct = (totalBytes / MAX_STORAGE_BYTES) * 100;
    const barPct = totalBytes === 0 ? 0 : Math.min(100, Math.max(1, Math.round(rawPct)));
    const pctText = totalBytes === 0 ? "0%" : (rawPct < 1 ? "<1%" : `${Math.min(100, Math.round(rawPct))}%`);

    document.getElementById("dash-storage-pct-sub").textContent = `${pctText} of 1 GB quota`;
    document.getElementById("storage-bar-fill").style.width = `${barPct}%`;
    document.getElementById("storage-pct-label").textContent = pctText;
    document.getElementById("storage-bar-label").textContent = `${formatted} / 1 GB • <100 MB/file`;

    const donutCenter = document.getElementById("donut-center-pct");
    if (donutCenter) donutCenter.textContent = pctText;

    const docs = Number(stats.docs) || 0;
    const code = Number(stats.code) || 0;
    const media = Number(stats.media) || 0;
    const other = Number(stats.other) || 0;
    const totalCount = docs + code + media + other;

    document.getElementById("cat-docs-count").textContent = docs;
    document.getElementById("cat-code-count").textContent = code;
    document.getElementById("cat-media-count").textContent = media;
    document.getElementById("cat-other-count").textContent = other;

    document.getElementById("cat-docs-size").textContent = formatSize(Number(stats.docsBytes) || 0);
    document.getElementById("cat-code-size").textContent = formatSize(Number(stats.codeBytes) || 0);
    document.getElementById("cat-media-size").textContent = formatSize(Number(stats.mediaBytes) || 0);
    document.getElementById("cat-other-size").textContent = formatSize(Number(stats.otherBytes) || 0);

    const shareVal = n => totalCount > 0 ? Math.round((n / totalCount) * 100) : 0;
    const pDocs = shareVal(docs);
    const pCode = shareVal(code);
    const pMedia = shareVal(media);
    const pOther = shareVal(other);

    const sDocs = document.getElementById("share-docs");
    const sCode = document.getElementById("share-code");
    const sMedia = document.getElementById("share-media");
    const sOther = document.getElementById("share-other");
    if (sDocs) sDocs.textContent = `${pDocs}%`;
    if (sCode) sCode.textContent = `${pCode}%`;
    if (sMedia) sMedia.textContent = `${pMedia}%`;
    if (sOther) sOther.textContent = `${pOther}%`;

    const donut = document.getElementById("storage-donut");
    if (donut) {
        donut.style.setProperty("--p-docs", `${pDocs}%`);
        donut.style.setProperty("--p-code", `${pDocs + pCode}%`);
        donut.style.setProperty("--p-media", `${pDocs + pCode + pMedia}%`);
    }

    const pctOf = n => totalCount > 0 ? ((n / totalCount) * 100).toFixed(1) : 0;
    document.getElementById("seg-docs").style.width = `${pctOf(docs)}%`;
    document.getElementById("seg-code").style.width = `${pctOf(code)}%`;
    document.getElementById("seg-media").style.width = `${pctOf(media)}%`;
    document.getElementById("seg-other").style.width = `${pctOf(other)}%`;
}

function renderDashboardRecent(allFiles) {
    const tbody = document.getElementById("dash-recent-files");
    if (!tbody) return;

    const sorted = [...allFiles]
        .filter(f => f.type === "file")
        .sort((a, b) => (Number(b.modifiedEpoch) || 0) - (Number(a.modifiedEpoch) || 0))
        .slice(0, 6);

    if (!sorted.length) {
        tbody.innerHTML = `<tr><td colspan="5" class="empty">No files uploaded yet.</td></tr>`;
        return;
    }

    tbody.innerHTML = sorted.map(file => {
        const safeName = escapeHTML(file.name);
        const fpath = escapeHTML(file.folderPath || "");
        const sizeNum = Number(file.size) || 0;
        const catOnly = escapeHTML(file.category || "file");
        return `
        <tr>
            <td>
                <button class="folder-link" data-action="view" data-name="${safeName}" data-fpath="${fpath}" data-size="${sizeNum}">
                    ${getFileSvg(false)}
                    <span>${safeName}</span>
                </button>
            </td>
            <td><span class="type-tag">${catOnly}</span></td>
            <td class="mono-cell">${formatSize(sizeNum)}</td>
            <td class="mono-cell">${escapeHTML(file.modified || "Unknown")}</td>
            <td><button class="action-btn edit-btn" data-action="view" data-name="${safeName}" data-fpath="${fpath}" data-size="${sizeNum}">View</button></td>
        </tr>`;
    }).join("");
}

function updatePathBar() {
    const bar = document.getElementById("path-bar");
    const upBtn = document.getElementById("up-btn");
    if (!bar) return;

    const parts = currentPath ? currentPath.split("/") : [];
    upBtn.style.display = parts.length > 0 ? "inline-block" : "none";

    if (!parts.length) {
        bar.innerHTML = isCategoryView(currentPage)
            ? `<span class="crumb-sep">Showing files in this collection</span>`
            : "";
        return;
    }

    let html = `<button class="crumb-btn" data-nav-path="">Root</button>`;
    let accum = "";

    parts.forEach(part => {
        accum = accum ? `${accum}/${part}` : part;
        html += `<span class="crumb-sep">/</span>`;
        html += `<button class="crumb-btn" data-nav-path="${escapeHTML(accum)}">${escapeHTML(part)}</button>`;
    });
    bar.innerHTML = html;
}

function renderCollectionFolders() {
    const wrap = document.getElementById("collection-folders-wrap");
    const listEl = document.getElementById("collection-folders-list");
    const labelEl = document.getElementById("collection-folders-label");
    if (!wrap || !listEl) return;

    if (!isCategoryView(currentPage) || currentPath) {
        wrap.classList.add("hidden");
        listEl.innerHTML = "";
        return;
    }

    const matchingFolders = new Set();
    files.forEach(item => {
        if (item.type === "file" && item.category === currentPage && item.folderPath) {
            const topFolder = item.folderPath.split("/")[0];
            if (topFolder) matchingFolders.add(topFolder);
        }
    });

    let foldersToShow = [];
    if (matchingFolders.size > 0) {
        foldersToShow = Array.from(matchingFolders).sort((a, b) => a.localeCompare(b));
        if (labelEl) labelEl.textContent = "Folders in this Collection (click to open)";
    } else if (currentPage === "other") {
        foldersToShow = allVaultFolders.filter(p => !p.includes("/"));
        if (labelEl) labelEl.textContent = "All Folders (click to open)";
    }

    if (!foldersToShow.length) {
        wrap.classList.add("hidden");
        listEl.innerHTML = "";
        return;
    }

    wrap.classList.remove("hidden");
    listEl.innerHTML = foldersToShow.map(folderRelPath => {
        const label = folderRelPath.split("/").pop();
        return `
            <button type="button" class="collection-folder-chip" data-action="open-rel" data-relpath="${escapeHTML(folderRelPath)}">
                ${getFileSvg(true)}
                <span>${escapeHTML(label)}</span>
            </button>
        `;
    }).join("");
}

function navigateTo(path) {
    currentPath = path;
    preferredTargetFolder = path;
    if (currentPage === "explorer") {
        const encoded = path ? path.split("/").map(encodeURIComponent).join("/") : "";
        setInternalUrl(encoded ? `/explorer/${encoded}` : "/explorer", false);
    }
    loadFiles();
}

function navigateUp() {
    if (!currentPath) return;
    const parts = currentPath.split("/");
    parts.pop();
    navigateTo(parts.join("/"));
}

function formatSize(bytes) {
    if (!bytes || bytes <= 0) return "0 B";
    const units = ["B", "KB", "MB", "GB", "TB"];
    const index = Math.floor(Math.log(bytes) / Math.log(1024));
    return `${(bytes / Math.pow(1024, index)).toFixed(1)} ${units[Math.min(index, units.length - 1)]}`;
}

function getFileSvg(isFolder) {
    if (isFolder) {
        return `<svg class="svg-ico" viewBox="0 0 24 24" fill="none" stroke="#b07428" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M3 6.5A2 2 0 0 1 5 4.5h4l2 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-11z" fill="#fef3c7"/></svg>`;
    }
    return `<svg class="svg-ico" viewBox="0 0 24 24" fill="none" stroke="#5b4ce0" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M14 2.5H7a2 2 0 0 0-2 2v15a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V7.5l-5-5z" fill="#eef2ff"/><polyline points="14 2.5 14 7.5 19 7.5"/></svg>`;
}

function renderFiles() {
    const search = document.getElementById("search").value.toLowerCase();
    const filterSelect = document.getElementById("filter");
    const filter = isCategoryView(currentPage) && !currentPath ? "file" : filterSelect.value;
    const sortBy = document.getElementById("sort-by")?.value || "name";

    let list = files.filter(file => {
        if (isCategoryView(currentPage) && !currentPath && file.type !== "file") return false;
        const fpath = file.folderPath || "";
        const matchesName = file.name.toLowerCase().includes(search) ||
                            fpath.toLowerCase().includes(search);
        const matchesType = filter === "all" || file.type === filter;
        const matchesCat = !isCategoryView(currentPage) || Boolean(currentPath) || file.category === currentPage;
        return matchesName && matchesType && matchesCat;
    });

    list = [...list].sort((a, b) => {
        if (a.type !== b.type) return a.type === "folder" ? -1 : 1;
        if (sortBy === "date") return (Number(b.modifiedEpoch) || 0) - (Number(a.modifiedEpoch) || 0);
        if (sortBy === "size") return (Number(b.size) || 0) - (Number(a.size) || 0);
        return a.name.localeCompare(b.name);
    });

    const tbody = document.getElementById("file-list");
    if (!list.length) {
        tbody.innerHTML = `<tr><td colspan="5" class="empty">No matching items found.</td></tr>`;
    } else {
        tbody.innerHTML = list.map(file => {
            const isFolder = file.type === "folder";
            const safeName = escapeHTML(file.name);
            const rawFolder = file.folderPath !== undefined ? file.folderPath : currentPath;
            const itemFolder = escapeHTML(rawFolder);
            const sizeNum = Number(file.size) || 0;
            const catOnly = isFolder ? "folder" : escapeHTML(file.category || "file");

            const nameCell = isFolder
                ? `<button class="folder-link" data-action="open" data-name="${safeName}" data-fpath="${itemFolder}">${getFileSvg(true)}<span>${safeName}</span></button>`
                : `<button class="folder-link" data-action="view" data-name="${safeName}" data-fpath="${itemFolder}" data-size="${sizeNum}">${getFileSvg(false)}<span>${safeName}</span></button>`;

            const fileActions = !isFolder
                ? `<button class="action-btn edit-btn" data-action="view" data-name="${safeName}" data-fpath="${itemFolder}" data-size="${sizeNum}">Open / Edit</button>
                   <button class="action-btn download-btn" data-action="download" data-name="${safeName}" data-fpath="${itemFolder}">Download</button>`
                : `<button class="action-btn edit-btn" data-action="add-inside" data-name="${safeName}" data-fpath="${itemFolder}">+ Add File</button>`;

            return `
            <tr>
                <td>${nameCell}</td>
                <td><span class="type-tag">${catOnly}</span></td>
                <td class="mono-cell">${formatSize(sizeNum)}</td>
                <td class="mono-cell">${escapeHTML(file.modified || "Unknown")}</td>
                <td>
                    <div class="action-group">
                        ${fileActions}
                        <button class="action-btn rename-btn" data-action="rename" data-name="${safeName}" data-fpath="${itemFolder}">Rename</button>
                        <button class="action-btn delete-btn" data-action="delete" data-name="${safeName}" data-type="${file.type}" data-fpath="${itemFolder}">Delete</button>
                    </div>
                </td>
            </tr>`;
        }).join("");
    }
    document.getElementById("item-count").textContent = `${list.length} items`;
}

function escapeHTML(value) {
    return String(value ?? "").replace(/[&<>"']/g, char => ({
        "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;"
    })[char]);
}

document.addEventListener("click", event => {
    const crumb = event.target.closest(".crumb-btn");
    if (crumb) {
        navigateTo(crumb.dataset.navPath || "");
        return;
    }

    const btn = event.target.closest("[data-action]");
    if (!btn) return;

    const action = btn.dataset.action;
    const name = btn.dataset.name;
    const fpath = btn.dataset.fpath !== undefined ? btn.dataset.fpath : currentPath;
    const size = Number(btn.dataset.size) || 0;

    if (action === "open-rel") {
        navigateTo(btn.dataset.relpath || "");
    } else if (action === "open") {
        const next = fpath ? `${fpath}/${name}` : name;
        navigateTo(next);
    } else if (action === "add-inside") {
        const targetFolder = fpath ? `${fpath}/${name}` : name;
        preferredTargetFolder = targetFolder;
        openNewFileModal(targetFolder);
    } else if (action === "view") {
        openFileViewer(name, fpath, size);
    } else if (action === "download") {
        window.location.href = buildDownloadUrl(fpath, name);
    } else if (action === "rename") {
        openRenameModal(name, fpath);
    } else if (action === "delete") {
        deleteItem(name, btn.dataset.type, fpath);
    }
});

/* ================= UNIVERSAL FILE VIEWER & TEXT EDITOR ================= */
function getExt(filename) {
    const idx = filename.lastIndexOf(".");
    return idx >= 0 ? filename.slice(idx + 1).toLowerCase() : "";
}
function isImageExt(ext) { return ["png", "jpg", "jpeg", "gif", "webp", "svg", "bmp", "ico"].includes(ext); }
function isVideoExt(ext) { return ["mp4", "m4v", "webm", "mov", "ogv"].includes(ext); }
function isAudioExt(ext) { return ["mp3", "wav", "ogg", "m4a", "flac"].includes(ext); }
function isTextExt(ext) {
    return ["txt", "md", "log", "csv", "json", "xml", "yaml", "yml", "ini", "conf", "env",
        "c", "h", "cpp", "hpp", "py", "js", "mjs", "ts", "css", "html", "htm",
        "sh", "sql", "java", "rs", "go", "rtf", "toml", "gitignore"].includes(ext);
}

function toggleViewerZoom() {
    const img = document.querySelector("#viewer-body .viewer-img");
    const zoomBtn = document.getElementById("viewer-zoom-btn");
    if (!img || !zoomBtn) return;

    imageZoomLevel = imageZoomLevel === 1 ? 1.85 : (imageZoomLevel === 1.85 ? 2.6 : 1);
    img.style.transform = `scale(${imageZoomLevel})`;
    img.style.transformOrigin = "center center";
    zoomBtn.textContent = imageZoomLevel === 1 ? "Zoom 1x" : `Zoom ${imageZoomLevel}x`;
}

async function openFileViewer(name, folderPath, size = 0) {
    if (size >= MAX_FILE_BYTES) {
        return showToast("File must be less than 100 MB to preview. Please download instead.");
    }

    const ext = getExt(name);
    viewerState = { name, folderPath, size, isEditable: false };
    imageZoomLevel = 1;

    const saveBtn = document.getElementById("viewer-save-btn");
    if (saveBtn) saveBtn.classList.add("hidden");

    if (isImageExt(ext) || isVideoExt(ext) || isAudioExt(ext) || ext === "pdf") {
        renderMediaInViewer(name, folderPath, size, ext);
        return;
    }
    if (isTextExt(ext) && size <= TEXT_INLINE_LIMIT) {
        await renderEditableTextInViewer(name, folderPath, size);
        return;
    }
    if (isTextExt(ext) && size > TEXT_INLINE_LIMIT) {
        renderLargeTextInViewer(name, folderPath, size);
        return;
    }
    renderBinaryFallbackInViewer(name, folderPath, size, ext);
}

function renderMediaInViewer(name, folderPath, size, ext) {
    const body = document.getElementById("viewer-body");
    const zoomBtn = document.getElementById("viewer-zoom-btn");
    const saveBtn = document.getElementById("viewer-save-btn");
    const previewUrl = buildPreviewUrl(folderPath, name, false);

    document.getElementById("viewer-filename").textContent = name;
    document.getElementById("viewer-meta").textContent = `${ext.toUpperCase() || "FILE"} • ${formatSize(size)}`;
    body.classList.remove("light-bg");

    if (zoomBtn) {
        zoomBtn.classList.toggle("hidden", !isImageExt(ext));
        zoomBtn.textContent = "Zoom 1x";
    }
    if (saveBtn) saveBtn.classList.add("hidden");

    if (isImageExt(ext)) {
        body.innerHTML = `<img class="viewer-img" src="${escapeHTML(previewUrl)}" alt="${escapeHTML(name)}" onclick="toggleViewerZoom()">`;
    } else if (isVideoExt(ext)) {
        body.innerHTML = `<video class="viewer-video" controls autoplay playsinline src="${escapeHTML(previewUrl)}">Video playback not supported.</video>`;
    } else if (isAudioExt(ext)) {
        body.innerHTML = `<div class="viewer-audio-wrap"><strong>${escapeHTML(name)}</strong><div style="font-size:12px;color:#94a3b8;margin-top:4px;">${formatSize(size)}</div><audio controls autoplay src="${escapeHTML(previewUrl)}"></audio></div>`;
    } else if (ext === "pdf") {
        body.classList.add("light-bg");
        body.innerHTML = `<iframe class="viewer-frame" src="${escapeHTML(previewUrl)}" title="${escapeHTML(name)}"></iframe>`;
    }

    document.getElementById("viewer-modal").classList.add("show");
    pushModalHistory("viewer-modal");
}

async function renderEditableTextInViewer(name, folderPath, size) {
    try {
        const res = await request("read", { name }, { path: folderPath });
        const body = document.getElementById("viewer-body");
        const zoomBtn = document.getElementById("viewer-zoom-btn");
        const saveBtn = document.getElementById("viewer-save-btn");

        if (zoomBtn) zoomBtn.classList.add("hidden");
        if (saveBtn) saveBtn.classList.remove("hidden");

        const rawContent = String(res.content || "");
        const lineCount = rawContent.split("\n").length;

        viewerState.isEditable = true;
        document.getElementById("viewer-filename").textContent = name;
        document.getElementById("viewer-meta").textContent = `${lineCount} lines • ${formatSize(Number(res.size) || size)} • Editable`;
        body.classList.add("light-bg");

        body.innerHTML = `<textarea id="viewer-editor" class="viewer-editor" spellcheck="false" aria-label="Edit file content"></textarea>`;
        const editor = document.getElementById("viewer-editor");
        editor.value = rawContent;

        document.getElementById("viewer-modal").classList.add("show");
        pushModalHistory("viewer-modal");
    } catch (error) {
        if ((error.message || "").toLowerCase().includes("binary")) {
            renderBinaryFallbackInViewer(name, folderPath, size, getExt(name));
        } else {
            showToast(error.message);
        }
    }
}

async function saveViewerFile() {
    if (!viewerState.name || !viewerState.isEditable) return;
    const editor = document.getElementById("viewer-editor");
    const saveBtn = document.getElementById("viewer-save-btn");
    if (!editor) return;

    const content = editor.value;
    const byteSize = new Blob([content]).size;
    if (byteSize >= MAX_FILE_BYTES) {
        return showToast("File must be less than 100 MB.");
    }

    if (saveBtn) {
        saveBtn.disabled = true;
        saveBtn.textContent = "Saving...";
    }

    try {
        await request("save", { name: viewerState.name, content }, { path: viewerState.folderPath });
        viewerState.size = byteSize;
        const lineCount = content.split("\n").length;
        document.getElementById("viewer-meta").textContent = `${lineCount} lines • ${formatSize(byteSize)} • Saved`;
        showToast(`Saved "${viewerState.name}"`);
        await loadFiles();
    } catch (err) {
        showToast(err.message);
    } finally {
        if (saveBtn) {
            saveBtn.disabled = false;
            saveBtn.textContent = "Save Changes";
        }
    }
}

function renderLargeTextInViewer(name, folderPath, size) {
    const body = document.getElementById("viewer-body");
    const zoomBtn = document.getElementById("viewer-zoom-btn");
    const saveBtn = document.getElementById("viewer-save-btn");
    if (zoomBtn) zoomBtn.classList.add("hidden");
    if (saveBtn) saveBtn.classList.add("hidden");
    const textUrl = buildPreviewUrl(folderPath, name, true);

    document.getElementById("viewer-filename").textContent = name;
    document.getElementById("viewer-meta").textContent = `Text Stream • ${formatSize(size)} • Too large for inline edit`;
    body.classList.add("light-bg");
    body.innerHTML = `<iframe class="viewer-frame" sandbox="" src="${escapeHTML(textUrl)}" title="${escapeHTML(name)}"></iframe>`;

    document.getElementById("viewer-modal").classList.add("show");
    pushModalHistory("viewer-modal");
}

function renderBinaryFallbackInViewer(name, folderPath, size, ext) {
    const body = document.getElementById("viewer-body");
    const zoomBtn = document.getElementById("viewer-zoom-btn");
    const saveBtn = document.getElementById("viewer-save-btn");
    if (zoomBtn) zoomBtn.classList.add("hidden");
    if (saveBtn) saveBtn.classList.add("hidden");

    document.getElementById("viewer-filename").textContent = name;
    document.getElementById("viewer-meta").textContent = `${(ext || "BINARY").toUpperCase()} • ${formatSize(size)}`;
    body.classList.add("light-bg");
    body.innerHTML = `
        <div class="viewer-binary-card">
            <h3>${escapeHTML(name)}</h3>
            <p>Size: <strong>${formatSize(size)}</strong>. This format cannot be edited inline.</p>
            <div class="header-btns" style="justify-content:center;">
                <button type="button" class="outline-btn" onclick="openRawTextStream()">View as Raw Text</button>
                <button type="button" class="primary-btn" onclick="downloadCurrentViewerFile()">Download</button>
            </div>
        </div>`;

    document.getElementById("viewer-modal").classList.add("show");
    pushModalHistory("viewer-modal");
}

function openRawTextStream() {
    renderLargeTextInViewer(viewerState.name, viewerState.folderPath, viewerState.size);
}

function downloadCurrentViewerFile() {
    if (!viewerState.name) return;
    window.location.href = buildDownloadUrl(viewerState.folderPath, viewerState.name);
}

function closeViewerModal() {
    imageZoomLevel = 1;
    viewerState.isEditable = false;
    document.getElementById("viewer-body").innerHTML = "";
    document.getElementById("viewer-modal").classList.remove("show");
}

/* ================= MODALS & FILE CRUD ================= */
function populateFolderSelect(selectId, selectedFolder = "") {
    const select = document.getElementById(selectId);
    if (!select) return;

    const options = [""].concat(allVaultFolders.filter(Boolean));
    const unique = Array.from(new Set(options));
    if (selectedFolder && !unique.includes(selectedFolder)) {
        unique.push(selectedFolder);
    }

    select.innerHTML = unique.map(p => {
        const label = p ? `/${p}` : "/ (Root Vault)";
        return `<option value="${escapeHTML(p)}">${escapeHTML(label)}</option>`;
    }).join("");

    select.value = unique.includes(selectedFolder) ? selectedFolder : "";
}

function openModal() {
    closeMobileMenus();
    const sub = document.getElementById("folder-modal-sub");
    if (sub) {
        sub.textContent = currentPath
            ? `Creating inside /${currentPath}`
            : "Enter a name for the new directory in Root Vault.";
    }
    document.getElementById("modal").classList.add("show");
    pushModalHistory("modal");
    document.getElementById("folder-name").focus();
}
function closeModal() {
    document.getElementById("modal").classList.remove("show");
    document.getElementById("folder-name").value = "";
}
function openNewFileModal(targetFolder = "") {
    closeMobileMenus();
    const chosen = targetFolder || preferredTargetFolder || currentPath || "";
    populateFolderSelect("newfile-folder", chosen);
    document.getElementById("newfile-modal").classList.add("show");
    pushModalHistory("newfile-modal");
    document.getElementById("newfile-name").focus();
}
function closeNewFileModal() {
    document.getElementById("newfile-modal").classList.remove("show");
    document.getElementById("newfile-name").value = "";
    document.getElementById("newfile-content").value = "";
}
function openUploadModal(targetFolder = "") {
    closeMobileMenus();
    const chosen = targetFolder || preferredTargetFolder || currentPath || "";
    populateFolderSelect("upload-folder", chosen);
    document.getElementById("upload-modal").classList.add("show");
    pushModalHistory("upload-modal");
}
function closeUploadModal() {
    document.getElementById("upload-modal").classList.remove("show");
}
function confirmUploadFolderAndPick() {
    const select = document.getElementById("upload-folder");
    pendingUploadFolder = select ? select.value : (preferredTargetFolder || currentPath || "");
    preferredTargetFolder = pendingUploadFolder;
    closeUploadModal();
    const input = document.getElementById("file-input");
    if (input) input.click();
}

function openRenameModal(name, folderPath) {
    renameTarget = name;
    renameTargetPath = folderPath;
    const input = document.getElementById("rename-input");
    input.value = name;
    document.getElementById("rename-modal").classList.add("show");
    pushModalHistory("rename-modal");
    input.focus();
    input.select();
}

function closeRenameModal() {
    document.getElementById("rename-modal").classList.remove("show");
    renameTarget = "";
    renameTargetPath = "";
}

async function createFolder() {
    const name = document.getElementById("folder-name").value.trim();
    if (!name) return showToast("Enter a folder name.");
    try {
        const parentPath = currentPath || "";
        await request("create", { name }, { path: parentPath });
        const createdRel = parentPath ? `${parentPath}/${name}` : name;
        preferredTargetFolder = createdRel;
        if (!allVaultFolders.includes(createdRel)) {
            allVaultFolders.push(createdRel);
            allVaultFolders.sort((a, b) => a.localeCompare(b));
        }
        closeModal();
        showToast(`Folder "${name}" created — ready for + Add File or Upload`);
        await loadFiles();
    } catch (error) {
        showToast(error.message);
    }
}

async function createNewFile() {
    const name = document.getElementById("newfile-name").value.trim();
    const content = document.getElementById("newfile-content").value;
    const targetSelect = document.getElementById("newfile-folder");
    const targetPath = targetSelect ? targetSelect.value : (preferredTargetFolder || currentPath || "");

    if (!name) return showToast("Enter a file name.");

    const byteSize = new Blob([content]).size;
    if (byteSize >= MAX_FILE_BYTES) return showToast("File must be less than 100 MB.");
    if (currentVaultBytes + byteSize > MAX_STORAGE_BYTES) return showToast("Not enough storage space (1 GB max).");

    try {
        if (byteSize > 512 * 1024) {
            await uploadSingleFile(new File([content], name, { type: "text/plain;charset=utf-8" }), targetPath, 0);
        } else {
            await request("create_file", { name, content }, { path: targetPath });
        }
        preferredTargetFolder = targetPath;
        closeNewFileModal();
        showToast(targetPath ? `Created "${name}" in /${targetPath}` : `Created "${name}"`);
        await loadFiles();
    } catch (error) {
        showToast(error.message);
    }
}

async function submitRename() {
    const newName = document.getElementById("rename-input").value.trim();
    if (!newName || newName === renameTarget) return closeRenameModal();
    try {
        await request("rename", { name: renameTarget, newName }, { path: renameTargetPath });
        closeRenameModal();
        showToast("Item renamed");
        await loadFiles();
    } catch (error) {
        showToast(error.message);
    }
}

async function deleteItem(name, type, folderPath) {
    const msg = type === "folder" ? `Delete folder "${name}" and all contents?` : `Delete "${name}" permanently?`;
    if (!confirm(msg)) return;
    try {
        await request("delete", { name }, { path: folderPath });
        showToast("Item deleted");
        await loadFiles();
    } catch (error) {
        showToast(error.message);
    }
}

/* ================= UPLOAD QUEUE ================= */
function triggerUpload() {
    openUploadModal();
}

async function handleFileSelect(event) {
    const selected = Array.from(event.target.files || []);
    event.target.value = "";
    const folder = pendingUploadFolder;
    pendingUploadFolder = "";
    if (selected.length) await uploadFiles(selected, folder);
}

function sanitizeClientFilename(rawName) {
    const base = String(rawName || "upload.bin")
        .split("/")
        .pop()
        .split("\\")
        .pop()
        .replace(/[\x00-\x1f\x7f]/g, "")
        .trim();
    return base || "upload.bin";
}

function renderUploadQueue() {
    const listEl = document.getElementById("upload-queue-list");
    if (!listEl) return;

    listEl.innerHTML = queueEntries.map(item => `
        <div class="queue-row state-${escapeHTML(item.status)}">
            <span class="queue-name">${escapeHTML(item.name)}</span>
            <span class="queue-meta">${escapeHTML(item.label)}</span>
        </div>
    `).join("");
}

function cancelActiveUpload() {
    uploadCancelled = true;
    if (activeXHR) {
        try { activeXHR.abort(); } catch (_) {}
        activeXHR = null;
    }
    showToast("Upload queue cancelled");
}

function uploadSingleFile(file, folderPath, queueIdx = -1) {
    return new Promise((resolve, reject) => {
        if (uploadCancelled) return reject(new Error("Upload cancelled"));
        if (!sessionToken) return reject(new Error("Please sign in before uploading."));
        if (file.size >= MAX_FILE_BYTES) {
            return reject(new Error(`"${file.name}" must be less than 100 MB.`));
        }
        if (currentVaultBytes + file.size > MAX_STORAGE_BYTES) {
            return reject(new Error(`Not enough space for "${file.name}" (1 GB vault limit).`));
        }

        const safeFileName = sanitizeClientFilename(file.name);
        const statusText = document.getElementById("upload-status-text");
        const statusPct = document.getElementById("upload-status-pct");
        const fill = document.getElementById("upload-progress-fill");

        if (queueIdx >= 0 && queueEntries[queueIdx]) {
            queueEntries[queueIdx].status = "active";
            queueEntries[queueIdx].label = `Uploading • ${formatSize(file.size)}`;
            renderUploadQueue();
        }

        if (statusText) {
            statusText.textContent = queueEntries.length > 1
                ? `Uploading (${queueIdx + 1}/${queueEntries.length}): ${safeFileName}`
                : `Uploading ${safeFileName} (${formatSize(file.size)})`;
        }
        if (statusPct) statusPct.textContent = "0%";
        if (fill) fill.style.width = "0%";

        const params = {
            action: "upload",
            path: folderPath || "",
            filename: safeFileName,
            size: String(file.size),
            token: sessionToken
        };

        const xhr = new XMLHttpRequest();
        activeXHR = xhr;
        xhr.open("POST", `${API}?${new URLSearchParams(params).toString()}`, true);
        xhr.setRequestHeader("Content-Type", "application/octet-stream");
        xhr.setRequestHeader("X-File-Size", String(file.size));
        if (sessionToken) xhr.setRequestHeader("Authorization", `Bearer ${sessionToken}`);

        xhr.upload.onprogress = e => {
            if (e.lengthComputable) {
                const pct = Math.round((e.loaded / e.total) * 100);
                if (statusPct) statusPct.textContent = `${pct}%`;
                if (fill) fill.style.width = `${pct}%`;
                if (queueIdx >= 0 && queueEntries[queueIdx]) {
                    queueEntries[queueIdx].label = `${pct}% • ${formatSize(file.size)}`;
                    renderUploadQueue();
                }
            }
        };

        xhr.onload = () => {
            activeXHR = null;
            const raw = (xhr.responseText || "").trim();
            if (!raw) {
                if (xhr.status >= 200 && xhr.status < 300) return resolve({ success: true });
                return reject(new Error(`Upload failed (${xhr.status})`));
            }
            try {
                const data = JSON.parse(raw);
                if (data.error) return reject(new Error(data.error));
                resolve(data);
            } catch (_) {
                if (xhr.status >= 200 && xhr.status < 300) return resolve({ success: true });
                reject(new Error(`Upload failed (${xhr.status})`));
            }
        };

        xhr.onabort = () => {
            activeXHR = null;
            reject(new Error("Upload cancelled"));
        };

        xhr.onerror = () => {
            activeXHR = null;
            reject(new Error(`Network error while uploading "${safeFileName}".`));
        };

        xhr.send(file);
    });
}

async function uploadFiles(fileList, explicitFolder = null) {
    const queue = Array.from(fileList || []);
    if (!queue.length) return;

    uploadCancelled = false;
    queueEntries = queue.map(f => ({
        name: f.name,
        status: "pending",
        label: `Queued • ${formatSize(f.size)}`
    }));

    const banner = document.getElementById("upload-banner");
    if (banner) banner.classList.remove("hidden");
    renderUploadQueue();

    let uploadedCount = 0;
    let failedMessages = [];
    const targetFolder = explicitFolder !== null ? explicitFolder : (preferredTargetFolder || currentPath || "");

    for (let i = 0; i < queue.length; i++) {
        if (uploadCancelled) {
            queueEntries[i].status = "skipped";
            queueEntries[i].label = "Cancelled";
            renderUploadQueue();
            continue;
        }
        const file = queue[i];
        try {
            await uploadSingleFile(file, targetFolder, i);
            currentVaultBytes += file.size;
            uploadedCount++;
            queueEntries[i].status = "done";
            queueEntries[i].label = `Done • ${formatSize(file.size)}`;
            renderUploadQueue();
        } catch (err) {
            queueEntries[i].status = "skipped";
            queueEntries[i].label = err.message;
            renderUploadQueue();
            if (!uploadCancelled) failedMessages.push(err.message);
        }
    }

    activeXHR = null;
    if (banner) banner.classList.add("hidden");
    queueEntries = [];

    if (uploadedCount > 0) {
        if (queue.length === 1) {
            showToast(targetFolder ? `Uploaded "${queue[0].name}" to /${targetFolder}` : `Uploaded "${queue[0].name}"`);
        } else {
            showToast(`Uploaded ${uploadedCount} of ${queue.length} files`);
        }
        await loadFiles();
    }

    if (failedMessages.length > 0) {
        setTimeout(() => showToast(failedMessages[0]), uploadedCount > 0 ? 1200 : 0);
    }
}

const dropZone = document.getElementById("drop-zone");
if (dropZone) {
    dropZone.addEventListener("dragover", e => { e.preventDefault(); dropZone.classList.add("drag-over"); });
    dropZone.addEventListener("dragleave", () => dropZone.classList.remove("drag-over"));
    dropZone.addEventListener("drop", async e => {
        e.preventDefault();
        dropZone.classList.remove("drag-over");
        const dropped = Array.from(e.dataTransfer?.files || []);
        if (dropped.length) await uploadFiles(dropped, preferredTargetFolder || currentPath || "");
    });
}

/* ================= ACCOUNT SETTINGS ================= */
async function handleUpdateProfile(event) {
    event.preventDefault();
    const displayName = document.getElementById("acc-display").value.trim();
    const bio = document.getElementById("acc-bio").value.trim();
    try {
        const res = await request("update_profile", { displayName, bio });
        currentUser = res.user;
        applyUserProfile(res.user);
        showToast("Profile updated");
    } catch (err) {
        showToast(err.message);
    }
}

async function handleChangePassword(event) {
    event.preventDefault();
    const currentPassword = document.getElementById("pw-current").value;
    const newPassword = document.getElementById("pw-new").value;
    const confirmPassword = document.getElementById("pw-confirm").value;

    if (newPassword.length < 6) return showToast("New password must be at least 6 characters.");
    if (newPassword !== confirmPassword) return showToast("New passwords do not match.");

    try {
        await request("change_password", { currentPassword, newPassword });
        document.getElementById("pw-current").value = "";
        document.getElementById("pw-new").value = "";
        document.getElementById("pw-confirm").value = "";
        showToast("Password updated successfully");
    } catch (err) {
        showToast(err.message);
    }
}

function openDeleteAccountModal() {
    document.getElementById("delete-acc-password").value = "";
    document.getElementById("delete-account-modal").classList.add("show");
    pushModalHistory("delete-account-modal");
    document.getElementById("delete-acc-password").focus();
}

function closeDeleteAccountModal() {
    document.getElementById("delete-account-modal").classList.remove("show");
    document.getElementById("delete-acc-password").value = "";
}

async function confirmDeleteAccount() {
    const password = document.getElementById("delete-acc-password").value;
    if (!password) return showToast("Enter your password to confirm.");
    try {
        await request("delete_account", { password });
        closeDeleteAccountModal();
        forceToLogin("Account permanently deleted.");
    } catch (err) {
        showToast(err.message);
    }
}

/* ================= USER NAVIGATION ================= */
function switchPage(page, skipUrlUpdate = false, replaceUrl = false) {
    closeMobileMenus();
    currentPage = page;
    if (isCategoryView(page)) {
        currentPath = "";
    }

    if (!skipUrlUpdate) {
        const encoded = currentPath ? currentPath.split("/").map(encodeURIComponent).join("/") : "";
        const route = (page === "explorer" && encoded) ? `/explorer/${encoded}` : `/${page}`;
        setInternalUrl(route, replaceUrl);
    }

    document.querySelectorAll(".nav-link").forEach(item => {
        item.classList.toggle("active", item.dataset.page === page);
    });

    const meta = {
        dashboard: { title: "Dashboard", crumb: "Workspace / Dashboard" },
        explorer:  { title: "All Files", crumb: "Workspace / All Files" },
        docs:      { title: "Documents", crumb: "Collections / Documents" },
        code:      { title: "Source Code", crumb: "Collections / Source Code" },
        media:     { title: "Media & Archives", crumb: "Collections / Media & Archives" },
        other:     { title: "Others", crumb: "Collections / Others" },
        account:   { title: "Profile & Security", crumb: "Settings / Profile & Security" }
    };

    const current = meta[page] || meta.dashboard;
    document.getElementById("page-title").textContent = current.title;
    document.getElementById("top-breadcrumb").textContent = current.crumb;

    document.getElementById("view-dashboard").classList.toggle("hidden", page !== "dashboard");
    document.getElementById("view-account").classList.toggle("hidden", page !== "account");

    const isRepo = page === "explorer" || isCategoryView(page);
    document.getElementById("view-repository").classList.toggle("hidden", !isRepo);

    if (isRepo) {
        document.getElementById("table-title").textContent = current.title;
        const filterEl = document.getElementById("filter");
        if (isCategoryView(page) && !currentPath) {
            filterEl.value = "file";
            filterEl.disabled = true;
        } else {
            filterEl.disabled = false;
        }
        loadFiles();
    } else if (page === "dashboard") {
        loadFiles();
    } else if (page === "account" && currentUser) {
        applyUserProfile(currentUser);
    }
}

document.querySelectorAll(".nav-link").forEach(link => {
    link.addEventListener("click", event => {
        event.preventDefault();
        if (link.dataset.page === "explorer") currentPath = "";
        switchPage(link.dataset.page);
    });
});

function showToast(message) {
    const toast = document.getElementById("toast");
    toast.textContent = message;
    toast.classList.add("show");
    clearTimeout(toast._timer);
    toast._timer = setTimeout(() => toast.classList.remove("show"), 3200);
}

/* ================= MODAL & ESCAPE CONTROLS ================= */
document.getElementById("mobile-menu-btn")?.addEventListener("click", () => toggleMobileMenu("user-sidebar"));
document.getElementById("sidebar-backdrop")?.addEventListener("click", closeMobileMenus);
document.getElementById("folder-name").addEventListener("keydown", e => {
    if (e.key === "Enter") createFolder();
});
document.getElementById("rename-input").addEventListener("keydown", e => {
    if (e.key === "Enter") submitRename();
});
document.addEventListener("keydown", e => {
    if (e.key === "Escape") {
        closeMobileMenus();
        closeAllModalsSilently();
    }
});
document.querySelectorAll(".modal-overlay").forEach(overlay => {
    overlay.addEventListener("click", e => {
        if (e.target === overlay) {
            if (overlay.id === "viewer-modal") closeViewerModal();
            else overlay.classList.remove("show");
        }
    });
});

checkInitialSession();
