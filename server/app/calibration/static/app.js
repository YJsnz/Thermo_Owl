(() => {
  const $ = (id) => document.getElementById(id);

  const state = {
    step: 1,
    stepDeg: 2,
    gimbal: {
      connected: false,
      mode: "IDLE",
      calibrated: false,
      armed: false,
      pwm: false,
      pan_deg: 0,
      tilt_deg: 0,
      sq_speed: 95,
    },
    geometry: {
      height_mm: 750,
      tilt_ref_cdeg: 3500,
      pan_offset_cdeg: 0,
      y_near_mm: 500,
      y_far_mm: 1500,
      x_half_mm: 500,
    },
    // 顺时针录点顺序：1 左上(TL) -> 2 右上(TR) -> 3 右下(BR) -> 4 左下(BL)
    activeCpIdx: 0,
    controlPoints: [
      { label: "TL", name: "① 左上", x_mm: -500, y_mm: 1500, pan_deg: null, tilt_deg: null },
      { label: "TR", name: "② 右上", x_mm: 500, y_mm: 1500, pan_deg: null, tilt_deg: null },
      { label: "BR", name: "③ 右下", x_mm: 500, y_mm: 500, pan_deg: null, tilt_deg: null },
      { label: "BL", name: "④ 左下", x_mm: -500, y_mm: 500, pan_deg: null, tilt_deg: null },
    ],
    validationPoints: [
      { label: "VAL1", x_mm: 0, y_mm: 1000, measured_dx_mm: 0, measured_dy_mm: 0, error_mm: null },
      { label: "VAL2", x_mm: 250, y_mm: 800, measured_dx_mm: 0, measured_dy_mm: 0, error_mm: null },
    ],
    fitSummary: null,
    valSummary: null,
    lastSavedPkg: null,
    pollTimer: null,
  };

  async function api(path, opts = {}) {
    const res = await fetch(path, {
      headers: { "Content-Type": "application/json" },
      ...opts,
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(data.detail || `HTTP ${res.status}`);
    return data;
  }

  function mapToSvg(x_mm, y_mm) {
    const px = 300 + (x_mm / 650) * 230;
    const py = 408 - ((y_mm - 350) / 1300) * 340;
    return [px, py];
  }

  function projectAnglesToGround(pan_deg, tilt_deg) {
    const geom = state.geometry;
    const tref = geom.tilt_ref_cdeg / 100.0;
    const poff = (geom.pan_offset_cdeg || 0) / 100.0;
    const pitchDown = tref - tilt_deg;
    if (pitchDown <= 8 || pitchDown >= 85) return null;
    const r = geom.height_mm / Math.tan((pitchDown * Math.PI) / 180);
    const rad = ((pan_deg - poff) * Math.PI) / 180;
    return [r * Math.sin(rad), r * Math.cos(rad)];
  }

  function renderArena() {
    const g = $("arenaDynamic");
    const geom = state.geometry;
    const [x0, y0] = mapToSvg(-geom.x_half_mm, geom.y_near_mm);
    const [x1, y1] = mapToSvg(geom.x_half_mm, geom.y_far_mm);
    const [cx, cy] = mapToSvg(0, (geom.y_near_mm + geom.y_far_mm) / 2);

    let html = "";
    // 理论 1m x 1m 基准虚线框
    html += `<rect x="${x0}" y="${y1}" width="${x1 - x0}" height="${y0 - y1}" fill="rgba(30,94,255,0.06)" stroke="rgba(96,165,250,0.45)" stroke-width="1.2" stroke-dasharray="6 4"/>`;
    // 中心十字
    html += `<line x1="${cx - 10}" y1="${cy}" x2="${cx + 10}" y2="${cy}" stroke="rgba(189,211,255,0.35)" stroke-width="1"/>`;
    html += `<line x1="${cx}" y1="${cy - 10}" x2="${cx}" y2="${cy + 10}" stroke="rgba(189,211,255,0.35)" stroke-width="1"/>`;
    // 标注
    html += `<text x="${x0}" y="${y1 - 8}" fill="#8da2c6" font-size="11" font-family="monospace">Y=${(geom.y_far_mm / 10).toFixed(0)}cm</text>`;
    html += `<text x="${x0}" y="${y0 + 16}" fill="#8da2c6" font-size="11" font-family="monospace">Y=${(geom.y_near_mm / 10).toFixed(0)}cm</text>`;

    // 根据已标定的角点角度，实时绘制真实标定多边形与 6x6 网格预览
    const projected = state.controlPoints.map((cp) => {
      if (cp.pan_deg === null) return null;
      const gxy = projectAnglesToGround(cp.pan_deg, cp.tilt_deg);
      if (!gxy) return null;
      return mapToSvg(
        Math.max(-650, Math.min(650, gxy[0])),
        Math.max(350, Math.min(1650, gxy[1]))
      );
    });
    const recPts = projected.filter(Boolean);
    if (recPts.length >= 2) {
      const ptsAttr = recPts.map((p) => `${p[0].toFixed(1)},${p[1].toFixed(1)}`).join(" ");
      html +=
        recPts.length === 4
          ? `<polygon points="${ptsAttr}" fill="rgba(52,211,153,0.14)" stroke="#34d399" stroke-width="2.2"/>`
          : `<polyline points="${ptsAttr}" fill="none" stroke="#34d399" stroke-width="2" stroke-dasharray="4 3"/>`;
    }
    if (projected[0] && projected[1] && projected[2] && projected[3]) {
      const [tl, tr, br, bl] = projected;
      for (let r = 0; r < 6; r++) {
        const v = r / 5;
        for (let c = 0; c < 6; c++) {
          const u = c / 5;
          const gx = (1 - v) * ((1 - u) * bl[0] + u * br[0]) + v * ((1 - u) * tl[0] + u * tr[0]);
          const gy = (1 - v) * ((1 - u) * bl[1] + u * br[1]) + v * ((1 - u) * tl[1] + u * tr[1]);
          html += `<circle cx="${gx.toFixed(1)}" cy="${gy.toFixed(1)}" r="2" fill="rgba(52,211,153,0.65)"/>`;
        }
      }
    }

    // 4 个顺时针标定角点（当前待录点高亮；已录点同时在真实投影处画实心绿点）
    state.controlPoints.forEach((cp, idx) => {
      const [px, py] = mapToSvg(cp.x_mm, cp.y_mm);
      const done = cp.pan_deg !== null;
      const isCur = idx === state.activeCpIdx;
      const color = done ? "#34d399" : isCur ? "#60a5fa" : "#38bdf8";
      if (isCur) {
        html += `<circle cx="${px}" cy="${py}" r="14" fill="rgba(96,165,250,0.16)" stroke="#60a5fa" stroke-width="1.5" stroke-dasharray="3 2"/>`;
      }
      html += `<polygon points="${px},${py - 7} ${px + 7},${py} ${px},${py + 7} ${px - 7},${py}" fill="${done ? "rgba(52,211,153,0.22)" : "rgba(56,189,248,0.18)"}" stroke="${color}" stroke-width="1.5"/>`;
      html += `<text x="${px + 12}" y="${py + 4}" fill="${color}" font-size="11" font-weight="700" font-family="monospace">${idx + 1}:${cp.label}</text>`;
      if (projected[idx]) {
        const [rx, ry] = projected[idx];
        html += `<circle cx="${rx}" cy="${ry}" r="4.5" fill="#34d399" stroke="#064e3b" stroke-width="1.2"/>`;
      }
    });

    // 2 个独立验证点 + 误差向量
    for (const vp of state.validationPoints) {
      const [px, py] = mapToSvg(vp.x_mm, vp.y_mm);
      html += `<circle cx="${px}" cy="${py}" r="8" fill="rgba(251,191,36,0.16)" stroke="#fbbf24" stroke-width="1.6" stroke-dasharray="3 2"/>`;
      html += `<text x="${px + 12}" y="${py + 4}" fill="#fbbf24" font-size="11" font-weight="700" font-family="monospace">${vp.label}</text>`;
      if (vp.measured_dx_mm || vp.measured_dy_mm) {
        const [ex, ey] = mapToSvg(vp.x_mm + vp.measured_dx_mm, vp.y_mm + vp.measured_dy_mm);
        html += `<line x1="${px}" y1="${py}" x2="${ex}" y2="${ey}" stroke="#f87171" stroke-width="2"/>`;
        html += `<circle cx="${ex}" cy="${ey}" r="3.5" fill="#f87171"/>`;
      }
    }

    // 估算当前激光落点
    const lxy = projectAnglesToGround(state.gimbal.pan_deg, state.gimbal.tilt_deg);
    const lx = lxy ? lxy[0] : 0;
    const ly = lxy ? lxy[1] : (geom.y_near_mm + geom.y_far_mm) / 2;
    const [sx, sy] = mapToSvg(
      Math.max(-650, Math.min(650, lx)),
      Math.max(350, Math.min(1650, ly))
    );
    html += `<circle cx="${sx}" cy="${sy}" r="22" fill="url(#laserGlow)"/>`;
    html += `<circle cx="${sx}" cy="${sy}" r="4.5" fill="#ff3358" stroke="#fff" stroke-width="1.4"/>`;
    html += `<text x="${sx + 10}" y="${sy - 10}" fill="#ffb3c1" font-size="10.5" font-family="monospace">${state.gimbal.pan_deg >= 0 ? "+" : ""}${state.gimbal.pan_deg.toFixed(1)}°, ${state.gimbal.tilt_deg >= 0 ? "+" : ""}${state.gimbal.tilt_deg.toFixed(1)}°</text>`;

    g.innerHTML = html;
  }

  function renderStatus(st, logs) {
    if (st) state.gimbal = st;
    const g = state.gimbal;
    const setPill = (id, on, text, cls = "ok") => {
      const el = $(id);
      el.className = "pill" + (on ? ` ${cls}` : "");
      el.querySelector("span").textContent = text;
    };
    setPill("pillConn", g.connected, g.connected ? (g.mock ? "MOCK 在线" : g.port) : "离线");
    setPill("pillCal", g.calibrated, "CAL");
    setPill("pillArm", g.armed, "ARM", g.armed ? "warn" : "ok");
    setPill("pillPwm", g.pwm, "PWM", g.pwm ? "warn" : "ok");

    $("connectBtn").disabled = g.connected;
    $("disconnectBtn").disabled = !g.connected;
    $("valPan").textContent = `${g.pan_deg >= 0 ? "+" : ""}${Number(g.pan_deg).toFixed(1)}°`;
    $("valTilt").textContent = `${g.tilt_deg >= 0 ? "+" : ""}${Number(g.tilt_deg).toFixed(1)}°`;
    $("hudMode").textContent = `MODE: ${g.mode}`;
    $("hudSpeed").textContent = `TRAP ${g.sq_speed}°/s`;

    if (logs) {
      const body = $("terminalBody");
      const atBottom = body.scrollHeight - body.scrollTop - body.clientHeight < 30;
      body.innerHTML = logs
        .map(
          (l) =>
            `<div class="log-line"><span class="log-ts">${l.ts}</span><span class="log-${l.dir.toLowerCase()}">[${l.dir}]</span><span>${escapeHtml(l.text)}</span></div>`
        )
        .join("");
      if (atBottom) body.scrollTop = body.scrollHeight;
    }
    renderArena();
  }

  function escapeHtml(s) {
    return String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  }

  async function autoSolveIfReady() {
    if (state.controlPoints.some((p) => p.pan_deg === null)) return;
    try {
      const d = await api("/api/v1/calibration/solve", {
        method: "POST",
        body: JSON.stringify({ control_points: state.controlPoints }),
      });
      state.geometry = d.geometry;
      state.fitSummary = d;
      $("fitResult").innerHTML =
        `已自动拟合：H=${d.geometry.height_mm}mm · tilt_ref=${(d.geometry.tilt_ref_cdeg / 100).toFixed(1)}° · pan_off=${(d.geometry.pan_offset_cdeg / 100).toFixed(1)}°<br/>` +
        `残差 RMSE=${d.fit_angle_rmse_deg}° (max ${d.fit_angle_max_deg}°)`;
      renderArena();
    } catch {}
  }

  function recordControlPoint(idx) {
    state.controlPoints[idx].pan_deg = Number(state.gimbal.pan_deg.toFixed(2));
    state.controlPoints[idx].tilt_deg = Number(state.gimbal.tilt_deg.toFixed(2));
    // 自动推进到下一个未记录角点（顺时针循环）
    const nextIdx = (idx + 1) % state.controlPoints.length;
    state.activeCpIdx = nextIdx;
    renderControlPoints();
    renderArena();
    autoSolveIfReady();
  }

  function renderControlPoints() {
    const curCp = state.controlPoints[state.activeCpIdx] || state.controlPoints[0];
    const recBtn = $("recordNextBtn");
    if (recBtn) recBtn.textContent = `● 记录当前角点（${curCp.name || curCp.label}）`;
    $("cpList").innerHTML = state.controlPoints
      .map(
        (cp, idx) => `
      <div class="pt-row ${cp.pan_deg !== null ? "done" : ""} ${idx === state.activeCpIdx ? "active-cp" : ""}" data-select-cp="${idx}">
        <span class="pt-tag">${cp.label}</span>
        <div class="pt-meta">
          <span>${cp.name || cp.label}</span>
          <span class="pt-coord">${
            cp.pan_deg !== null
              ? `${cp.pan_deg.toFixed(1)}°, ${cp.tilt_deg.toFixed(1)}°`
              : "未记录"
          }</span>
        </div>
        <button class="btn btn-ghost btn-xs" data-record-cp="${idx}">记录</button>
      </div>`
      )
      .join("");
    document.querySelectorAll("[data-select-cp]").forEach((row) => {
      row.onclick = (e) => {
        if (e.target.closest("[data-record-cp]")) return;
        state.activeCpIdx = Number(row.dataset.selectCp);
        renderControlPoints();
        renderArena();
      };
    });
    document.querySelectorAll("[data-record-cp]").forEach((btn) => {
      btn.onclick = () => recordControlPoint(Number(btn.dataset.recordCp));
    });
  }

  function renderValidationPoints() {
    $("vpList").innerHTML = state.validationPoints
      .map(
        (vp, idx) => `
      <div class="pt-row vp">
        <span class="pt-tag">${vp.label}</span>
        <div class="pt-meta">
          <span>(${vp.x_mm} mm, ${vp.y_mm} mm)</span>
          <div class="vp-inputs">
            <input type="number" step="1" value="${vp.measured_dx_mm}" data-vp-dx="${idx}" placeholder="dx mm" title="X偏差(mm)" />
            <input type="number" step="1" value="${vp.measured_dy_mm}" data-vp-dy="${idx}" placeholder="dy mm" title="Y偏差(mm)" />
          </div>
        </div>
        <button class="btn btn-ghost btn-xs" data-goto-vp="${idx}">前往</button>
      </div>`
      )
      .join("");

    document.querySelectorAll("[data-vp-dx]").forEach((inp) => {
      inp.oninput = () => {
        state.validationPoints[Number(inp.dataset.vpDx)].measured_dx_mm = Number(inp.value || 0);
        renderArena();
      };
    });
    document.querySelectorAll("[data-vp-dy]").forEach((inp) => {
      inp.oninput = () => {
        state.validationPoints[Number(inp.dataset.vpDy)].measured_dy_mm = Number(inp.value || 0);
        renderArena();
      };
    });
    document.querySelectorAll("[data-goto-vp]").forEach((btn) => {
      btn.onclick = async () => {
        const vp = state.validationPoints[Number(btn.dataset.gotoVp)];
        try {
          const d = await api("/api/v1/gimbal/goto-ground", {
            method: "POST",
            body: JSON.stringify({ x_mm: vp.x_mm, y_mm: vp.y_mm, geometry: state.geometry }),
          });
          renderStatus(d.status);
        } catch (e) {
          alert(e.message);
        }
      };
    });
  }

  function switchStep(step) {
    state.step = step;
    document.querySelectorAll(".step-tab").forEach((t) => t.classList.toggle("active", Number(t.dataset.step) === step));
    document.querySelectorAll(".step-body").forEach((b) => b.classList.toggle("active", b.id === `step-${step}`));
  }

  async function refreshPorts() {
    const d = await api("/api/v1/gimbal/ports");
    const sel = $("portSelect");
    const cur = sel.value;
    sel.innerHTML = d.ports.map((p) => `<option value="${p.port}">${p.port} — ${p.description}</option>`).join("");
    if (d.ports.some((p) => p.port === cur)) sel.value = cur;
    else if (d.ports.some((p) => p.port === "COM9")) sel.value = "COM9";
  }

  async function refreshHistory() {
    const d = await api("/api/v1/calibration/versions");
    const box = $("historyList");
    if (!d.versions.length) {
      box.innerHTML = `<div class="fit-empty">暂无已保存的标定版本</div>`;
      $("activeCalHint").textContent = "当前无激活标定版本";
      return;
    }
    $("activeCalHint").textContent = d.active ? `已激活 cal_id=${d.active.cal_id}` : "当前无激活标定版本";
    box.innerHTML = d.versions
      .map(
        (v) => `
      <div class="hist-item ${v.is_active ? "active" : ""}">
        <div class="hist-top">
          <span>cal_id #${v.cal_id} ${v.is_active ? "★ ACTIVE" : ""}</span>
          <span>${v.validation_passed ? "PASS" : "FAIL"}</span>
        </div>
        <div>RMSE: ${v.rmse_mm} mm · Max: ${v.max_err_mm} mm</div>
        <div class="hint-sm">${v.created_at}</div>
      </div>`
      )
      .join("");
  }

  async function poll() {
    try {
      const d = await api("/api/v1/gimbal/status");
      renderStatus(d.status, d.logs);
    } catch {}
  }

  // 事件绑定
  document.querySelectorAll(".step-tab").forEach((t) => (t.onclick = () => switchStep(Number(t.dataset.step))));
  document.querySelectorAll("[data-goto-step]").forEach((b) => (b.onclick = () => switchStep(Number(b.dataset.gotoStep))));

  document.querySelectorAll("#stepSizeGroup .seg-btn").forEach((btn) => {
    btn.onclick = () => {
      document.querySelectorAll("#stepSizeGroup .seg-btn").forEach((x) => x.classList.remove("active"));
      btn.classList.add("active");
      state.stepDeg = Number(btn.dataset.deg);
    };
  });

  $("refreshPortsBtn").onclick = refreshPorts;
  $("connectBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/gimbal/connect", { method: "POST", body: JSON.stringify({ port: $("portSelect").value }) });
      renderStatus(d.status);
    } catch (e) {
      alert(e.message);
    }
  };
  $("disconnectBtn").onclick = async () => {
    const d = await api("/api/v1/gimbal/disconnect", { method: "POST" });
    renderStatus(d.status);
  };
  $("initBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/gimbal/init", { method: "POST" });
      renderStatus(d.status);
    } catch (e) {
      alert(e.message);
    }
  };
  $("estopBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/gimbal/stop", { method: "POST" });
      renderStatus(d.status);
    } catch {}
  };
  $("dpadHomeBtn").onclick = $("qHomeBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/gimbal/home", { method: "POST" });
      renderStatus(d.status);
    } catch (e) {
      alert(e.message);
    }
  };

  document.querySelectorAll(".dpad-btn[data-dpan]").forEach((btn) => {
    btn.onclick = async () => {
      try {
        const d = await api("/api/v1/gimbal/jog", {
          method: "POST",
          body: JSON.stringify({
            dpan_deg: Number(btn.dataset.dpan) * state.stepDeg,
            dtilt_deg: Number(btn.dataset.dtilt) * state.stepDeg,
          }),
        });
        renderStatus(d.status);
      } catch (e) {
        alert(e.message);
      }
    };
  });

  const recNextBtn = $("recordNextBtn");
  if (recNextBtn) recNextBtn.onclick = () => recordControlPoint(state.activeCpIdx);

  const applyCornersBtn = $("applyCornersBtn");
  if (applyCornersBtn) {
    applyCornersBtn.onclick = async () => {
      const missing = state.controlPoints.filter((p) => p.pan_deg === null);
      if (missing.length) {
        alert(`请先按顺时针录完剩余角点：${missing.map((m) => m.label).join(", ")}`);
        return;
      }
      try {
        const d = await api("/api/v1/gimbal/apply-corners", {
          method: "POST",
          body: JSON.stringify({ corners: state.controlPoints, geometry: state.geometry }),
        });
        renderStatus(d.status);
        $("fitResult").innerHTML = `<span style="color:#0b875b;font-weight:700">✓ 已将 4 个顺时针角点下发到画正方形程序（SQCORNERS + GEOM）</span>`;
      } catch (e) {
        alert(e.message);
      }
    };
  }

  const drawCalSqBtn = $("drawCalSqBtn");
  if (drawCalSqBtn) {
    drawCalSqBtn.onclick = () =>
      api("/api/v1/gimbal/square", { method: "POST", body: JSON.stringify({ laps: 1 }) }).catch((e) => alert(e.message));
  }

  $("validateBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/calibration/validate", {
        method: "POST",
        body: JSON.stringify({ validation_points: state.validationPoints }),
      });
      state.valSummary = d;
      const box = $("valResult");
      box.className = "val-result " + (d.validation_passed ? "res-pass" : "res-fail");
      box.innerHTML =
        `验收结论：${d.validation_passed ? "PASS 通过" : "FAIL 超差（禁止启用）"}<br/>` +
        `RMSE = ${d.validation_rmse_mm} mm / Max = ${d.validation_max_err_mm} mm`;
    } catch (e) {
      alert(e.message);
    }
  };

  $("saveCalBtn").onclick = async () => {
    const pts = state.controlPoints.every((p) => p.pan_deg !== null)
      ? state.controlPoints
      : state.controlPoints.map((p) => ({ ...p, pan_deg: 0, tilt_deg: 0 }));
    try {
      const d = await api("/api/v1/calibration/save", {
        method: "POST",
        body: JSON.stringify({
          geometry: state.geometry,
          control_points: pts,
          validation_points: state.validationPoints,
          clearance_verified: $("clearanceChk").checked,
          activate: true,
          apply_to_device: true,
        }),
      });
      state.lastSavedPkg = d.package;
      $("valResult").className = "val-result " + (d.package.validation_passed ? "res-pass" : "res-fail");
      $("valResult").innerHTML =
        `已保存 cal_id #${d.cal_id} (${d.is_active ? "已激活" : "未激活"})` +
        `${d.applied_to_device ? " · 已下发 GEOM" : ""}<br/>` +
        `RMSE = ${d.package.validation_rmse_mm} mm / Max = ${d.package.validation_max_err_mm} mm`;
      await refreshHistory();
    } catch (e) {
      alert(e.message);
    }
  };

  $("exportJsonBtn").onclick = () => {
    const pkg = state.lastSavedPkg || {
      schema_version: "1.0",
      geometry: state.geometry,
      control_points: state.controlPoints,
      validation_points: state.validationPoints,
    };
    const blob = new Blob([JSON.stringify(pkg, null, 2)], { type: "application/json" });
    const a = document.createElement("a");
    a.href = URL.createObjectURL(blob);
    a.download = `thermo_owl_cal_${pkg.cal_id || "draft"}.json`;
    a.click();
  };

  $("qSquareBtn").onclick = () => api("/api/v1/gimbal/square", { method: "POST", body: JSON.stringify({ laps: 1 }) }).catch((e) => alert(e.message));
  $("qCornersBtn").onclick = () => api("/api/v1/gimbal/corners", { method: "POST" }).catch((e) => alert(e.message));
  $("qStartBtn").onclick = () => api("/api/v1/gimbal/start", { method: "POST" }).catch((e) => alert(e.message));
  $("speedSlider").oninput = () => ($("speedVal").textContent = `${$("speedSlider").value} °/s`);
  $("applySpeedBtn").onclick = () => api("/api/v1/gimbal/sqspeed", { method: "POST", body: JSON.stringify({ deg_s: Number($("speedSlider").value) }) }).catch((e) => alert(e.message));
  $("refreshHistBtn").onclick = refreshHistory;

  $("sendRawBtn").onclick = async () => {
    const cmd = $("rawCmdInput").value.trim();
    if (!cmd) return;
    $("rawCmdInput").value = "";
    try {
      await api("/api/v1/gimbal/raw", { method: "POST", body: JSON.stringify({ command: cmd }) });
      poll();
    } catch (e) {
      alert(e.message);
    }
  };
  $("rawCmdInput").addEventListener("keydown", (e) => {
    if (e.key === "Enter") $("sendRawBtn").click();
  });

  // 键盘方向键点动
  document.addEventListener("keydown", (e) => {
    if (["INPUT", "TEXTAREA", "SELECT"].includes(document.activeElement.tagName)) return;
    if (e.key === "Escape") {
      $("estopBtn").click();
      return;
    }
    if (e.code === "Space" && state.step === 1) {
      e.preventDefault();
      recordControlPoint(state.activeCpIdx);
      return;
    }
    const map = {
      ArrowLeft: [-1, 0],
      ArrowRight: [1, 0],
      ArrowUp: [0, 1],
      ArrowDown: [0, -1],
    };
    if (map[e.key] && state.gimbal.connected && state.gimbal.armed) {
      e.preventDefault();
      api("/api/v1/gimbal/jog", {
        method: "POST",
        body: JSON.stringify({ dpan_deg: map[e.key][0] * state.stepDeg, dtilt_deg: map[e.key][1] * state.stepDeg }),
      }).then((d) => renderStatus(d.status)).catch(() => {});
    }
  });

  renderControlPoints();
  renderValidationPoints();
  renderArena();
  refreshPorts();
  refreshHistory();
  poll();
  state.pollTimer = setInterval(poll, 450);
})();
