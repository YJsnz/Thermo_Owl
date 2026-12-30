(() => {
  const $ = (id) => document.getElementById(id);

  const state = {
    step: 1,
    speedScale: 1.5, // degrees per 65ms tick at full stick/key
    ws: null,
    wsOpen: false,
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
      tilt_ref_cdeg: 4500,
      pan_offset_cdeg: 0,
      y_near_mm: 500,
      y_far_mm: 1500,
      x_half_mm: 500,
    },
    // 4+1 点标定：前 4 点顺时针（远左->远右->近右->近左），第 5 点中心（可选，强烈推荐）
    activeCpIdx: 0,
    calPoints: [
      { label: "TL", name: "① 远左 (远离桌子)", u: 0, v: 1, x_mm: -500, y_mm: 1500, pan_deg: null, tilt_deg: null },
      { label: "TR", name: "② 远右 (远离桌子)", u: 1, v: 1, x_mm: 500, y_mm: 1500, pan_deg: null, tilt_deg: null },
      { label: "BR", name: "③ 近右 (靠近桌子)", u: 1, v: 0, x_mm: 500, y_mm: 500, pan_deg: null, tilt_deg: null },
      { label: "BL", name: "④ 近左 (靠近桌子)", u: 0, v: 0, x_mm: -500, y_mm: 500, pan_deg: null, tilt_deg: null },
      { label: "CTR", name: "⑤ 中心 (精修透视)", u: 0.5, v: 0.5, x_mm: 0, y_mm: 1000, pan_deg: null, tilt_deg: null, optional: true },
    ],
    homography: null,
    homResult: null,
    validationPoints: [
      { label: "VAL1", u: 0.5, v: 0.5, x_mm: 0, y_mm: 1000, measured_dx_mm: 0, measured_dy_mm: 0 },
      { label: "VAL2", u: 0.75, v: 0.3, x_mm: 250, y_mm: 800, measured_dx_mm: 0, measured_dy_mm: 0 },
    ],
    lastSavedPkg: null,
    joyVec: { x: 0, y: 0, active: false },
    keysHeld: new Set(),
    shiftHeld: false,
    arenaDrag: { active: false, lastX: 0, lastY: 0, accPan: 0, accTilt: 0 },
  };

  const CONTROL_TOKEN = (document.querySelector('meta[name="thermo-token"]') || {}).content || "";

  async function api(path, opts = {}) {
    const res = await fetch(path, {
      ...opts,
      headers: {
        "Content-Type": "application/json",
        ...(CONTROL_TOKEN ? { "X-Thermo-Token": CONTROL_TOKEN } : {}),
        ...(opts.headers || {}),
      },
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(data.detail || `HTTP ${res.status}`);
    return data;
  }

  function clearAllMotionInputs() {
    state.joyVec.active = false;
    state.joyVec.x = 0;
    state.joyVec.y = 0;
    state.keysHeld.clear();
    state.shiftHeld = false;
    state.arenaDrag.active = false;
    state.arenaDrag.accPan = 0;
    state.arenaDrag.accTilt = 0;
    if (joyPad) joyPad.classList.remove("dragging");
    if (joyKnob) joyKnob.style.transform = "translate(0px, 0px)";
  }

  // --- WebSocket 低延迟瞄准通道 ---
  let wsHbTimer = null;
  let wsReconnectTimer = null;
  function connectWs(forceReconnect = false) {
    if (forceReconnect && state.ws) {
      try {
        state.ws.close();
      } catch {}
    }
    if (wsReconnectTimer) {
      clearTimeout(wsReconnectTimer);
      wsReconnectTimer = null;
    }
    const proto = location.protocol === "https:" ? "wss:" : "ws:";
    const qs = CONTROL_TOKEN ? `?token=${encodeURIComponent(CONTROL_TOKEN)}` : "";
    const ws = new WebSocket(`${proto}//${location.host}/api/v1/ws/gimbal${qs}`);
    ws.onopen = () => {
      state.ws = ws;
      state.wsOpen = true;
      updateWsPill();
      if (wsHbTimer) clearInterval(wsHbTimer);
      wsHbTimer = setInterval(() => {
        if (state.wsOpen && state.ws && state.ws.readyState === WebSocket.OPEN) {
          state.ws.send(JSON.stringify({ type: "heartbeat" }));
        }
      }, 1500);
    };
    ws.onclose = () => {
      if (state.ws === ws) {
        state.wsOpen = false;
        updateWsPill();
      }
      if (wsHbTimer) {
        clearInterval(wsHbTimer);
        wsHbTimer = null;
      }
      wsReconnectTimer = setTimeout(() => connectWs(false), 1500);
    };
    ws.onmessage = (ev) => {
      try {
        const msg = JSON.parse(ev.data);
        if (msg.revoked) clearAllMotionInputs();
        if (msg.status) renderStatus(msg.status);
      } catch {}
    };
  }

  function updateWsPill() {
    const el = $("pillWs");
    if (!el) return;
    el.className = "pill" + (state.wsOpen ? " ok" : "");
    el.querySelector("span").textContent = state.wsOpen ? "WS 20Hz" : "WS 离线";
  }

  function sendJogFast(dpan, dtilt) {
    if (!state.gimbal.connected || !state.gimbal.calibrated || !state.gimbal.armed || state.gimbal.stop_latched) {
      clearAllMotionInputs();
      return;
    }
    if (Math.abs(dpan) < 0.05 && Math.abs(dtilt) < 0.05) return;
    if (state.wsOpen && state.ws && state.ws.readyState === WebSocket.OPEN) {
      state.ws.send(JSON.stringify({ type: "jog", dpan_deg: dpan, dtilt_deg: dtilt }));
    }
  }

  // --- 角度 <-> 视口投影（支持单应逆映射与通用透视） ---
  function angleToSvg(pan_deg, tilt_deg) {
    // 直接在可控角域空间可视化映射（Pan -70..+70 -> X, Tilt -35..+32 -> Y），确保任何安装姿态都能清晰看到完整形状与偏左/侧倾！
    const px = 300 + (pan_deg / 72) * 245;
    const py = 260 - ((tilt_deg - 4) / 42) * 185;
    return [Math.max(46, Math.min(554, px)), Math.max(36, Math.min(436, py))];
  }

  function evalHomLocal(hom, u, v) {
    const h = hom.h;
    const a = h[0] * u + h[1] * v + h[2];
    const b = h[3] * u + h[4] * v + h[5];
    const w = h[6] * u + h[7] * v + 1.0;
    if (w <= 0.05) return null;
    const pr = Math.atan(a / w);
    const tr = Math.atan((b / w) * Math.cos(pr));
    return [(pr * 180) / Math.PI, (tr * 180) / Math.PI + hom.tref_deg];
  }

  function renderArena() {
    const g = $("arenaDynamic");
    let html = "";

    // 原点参考十字 (0°, 0°)
    const [ox, oy] = angleToSvg(0, 0);
    html += `<line x1="${ox - 12}" y1="${oy}" x2="${ox + 12}" y2="${oy}" stroke="rgba(189,211,255,0.28)" stroke-width="1"/>`;
    html += `<line x1="${ox}" y1="${oy - 12}" x2="${ox}" y2="${oy + 12}" stroke="rgba(189,211,255,0.28)" stroke-width="1"/>`;
    html += `<text x="${ox + 8}" y="${oy + 12}" fill="#647aa3" font-size="10" font-family="monospace">HOME (0,0)</text>`;

    // 如果单应矩阵已求解：沿 (u,v) 透视边界画真实曲线边界 + 6x6 精确网格点！
    if (state.homography) {
      const hom = state.homography;
      const edgeUVs = [
        [0, 1, 1, 1], // TL -> TR
        [1, 1, 1, 0], // TR -> BR
        [1, 0, 0, 0], // BR -> BL
        [0, 0, 0, 1], // BL -> TL
      ];
      let polyPts = [];
      for (const [u0, v0, u1, v1] of edgeUVs) {
        for (let k = 0; k < 16; k++) {
          const t = k / 16;
          const pt = evalHomLocal(hom, u0 + (u1 - u0) * t, v0 + (v1 - v0) * t);
          if (pt) {
            const [sx, sy] = angleToSvg(pt[0], pt[1]);
            polyPts.push(`${sx.toFixed(1)},${sy.toFixed(1)}`);
          }
        }
      }
      if (polyPts.length > 4) {
        html += `<polygon points="${polyPts.join(" ")}" fill="rgba(52,211,153,0.13)" stroke="#34d399" stroke-width="2.2"/>`;
      }
      // 绘制透视校正 6x6 网格点
      for (let r = 0; r < 6; r++) {
        const v = r / 5;
        for (let c = 0; c < 6; c++) {
          const u = c / 5;
          const pt = evalHomLocal(hom, u, v);
          if (pt) {
            const [gx, gy] = angleToSvg(pt[0], pt[1]);
            html += `<circle cx="${gx.toFixed(1)}" cy="${gy.toFixed(1)}" r="2.2" fill="rgba(52,211,153,0.75)"/>`;
          }
        }
      }
    } else {
      // 未满 4 点前，按已录角点连接虚线
      const rec = state.calPoints.slice(0, 4).filter((p) => p.pan_deg !== null);
      if (rec.length >= 2) {
        const pts = rec.map((p) => angleToSvg(p.pan_deg, p.tilt_deg).map((v) => v.toFixed(1)).join(",")).join(" ");
        html += `<polyline points="${pts}" fill="none" stroke="#38bdf8" stroke-width="1.8" stroke-dasharray="5 3"/>`;
      }
    }

    // 绘制 4+1 标定点
    state.calPoints.forEach((cp, idx) => {
      const done = cp.pan_deg !== null;
      const isCur = idx === state.activeCpIdx;
      const [px, py] = done
        ? angleToSvg(cp.pan_deg, cp.tilt_deg)
        : [150 + cp.u * 300, 350 - cp.v * 240];
      const color = done ? (cp.optional ? "#fbbf24" : "#34d399") : isCur ? "#60a5fa" : "#476085";
      if (isCur) {
        html += `<circle cx="${px}" cy="${py}" r="14" fill="rgba(96,165,250,0.16)" stroke="#60a5fa" stroke-width="1.5" stroke-dasharray="3 2"/>`;
      }
      if (cp.optional) {
        html += `<circle cx="${px}" cy="${py}" r="6.5" fill="rgba(251,191,36,0.2)" stroke="${color}" stroke-width="1.8"/>`;
      } else {
        html += `<polygon points="${px},${py - 7} ${px + 7},${py} ${px},${py + 7} ${px - 7},${py}" fill="${done ? "rgba(52,211,153,0.32)" : "rgba(71,96,133,0.22)"}" stroke="${color}" stroke-width="1.8"/>`;
      }
      html += `<text x="${px + 11}" y="${py + 4}" fill="${color}" font-size="11" font-weight="700" font-family="monospace">${idx + 1}:${cp.label}</text>`;
    });

    // 独立验证点
    if (state.homography) {
      for (const vp of state.validationPoints) {
        const pt = evalHomLocal(state.homography, vp.u, vp.v);
        if (!pt) continue;
        const [vx, vy] = angleToSvg(pt[0], pt[1]);
        html += `<circle cx="${vx}" cy="${vy}" r="8" fill="rgba(251,191,36,0.12)" stroke="#fbbf24" stroke-width="1.5" stroke-dasharray="3 2"/>`;
        html += `<text x="${vx + 11}" y="${vy - 6}" fill="#fbbf24" font-size="10.5" font-family="monospace">${vp.label}</text>`;
      }
    }

    // 实时激光红点准星
    const [sx, sy] = angleToSvg(state.gimbal.pan_deg, state.gimbal.tilt_deg);
    html += `<circle cx="${sx}" cy="${sy}" r="22" fill="url(#laserGlow)"/>`;
    html += `<circle cx="${sx}" cy="${sy}" r="4.5" fill="#ff3358" stroke="#fff" stroke-width="1.5"/>`;
    html += `<text x="${sx + 10}" y="${sy - 10}" fill="#ffb3c1" font-size="11" font-weight="700" font-family="monospace">${state.gimbal.pan_deg >= 0 ? "+" : ""}${state.gimbal.pan_deg.toFixed(1)}°, ${state.gimbal.tilt_deg >= 0 ? "+" : ""}${state.gimbal.tilt_deg.toFixed(1)}°</text>`;

    g.innerHTML = html;
  }

  function escapeHtml(s) {
    return String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  }

  function renderStatus(st, logs) {
    if (st) {
      state.gimbal = st;
      if (st.stop_latched || !st.armed) clearAllMotionInputs();
    }
    const g = state.gimbal;
    const setPill = (id, on, text, cls = "ok") => {
      const el = $(id);
      if (!el) return;
      el.className = "pill" + (on ? ` ${cls}` : "");
      el.querySelector("span").textContent = text;
    };
    setPill("pillConn", g.connected, g.connected ? (g.mock ? "MOCK 在线" : g.port) : "离线");
    setPill("pillCal", g.calibrated, "CAL");
    setPill("pillArm", g.armed && !g.stop_latched, g.stop_latched ? "STOP 锁存" : "ARM", g.stop_latched ? "warn" : "ok");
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

  async function autoSolveHomography() {
    const corners = state.calPoints.slice(0, 4);
    if (corners.some((p) => p.pan_deg === null)) return;
    const ctr = state.calPoints[4];
    const payload = {
      corners,
      center_point: ctr.pan_deg !== null ? { pan_deg: ctr.pan_deg, tilt_deg: ctr.tilt_deg } : null,
    };
    try {
      const d = await api("/api/v1/calibration/solve-homography", {
        method: "POST",
        body: JSON.stringify(payload),
      });
      state.homography = d.homography;
      state.homResult = d;
      $("hudCalMode").textContent = d.used_center_point ? "MODEL: 5PT HOMOG" : "MODEL: 4PT HOMOG";
      const swapWarn = d.swapped_near_far ? `<br/><span style="color:#b36b00">⚠ 检测到远近边录反，已自动纠正为远边在上/近边在下</span>` : "";
      const ctrInfo = d.used_center_point ? ` · 中心拟合误差=${d.center_err_deg}°` : "（建议再录 ⑤ 中心点精修）";
      $("fitResult").innerHTML =
        `<b>3×3 单应矩阵已就绪</b> · tilt_ref=${d.homography.tref_deg.toFixed(1)}°${ctrInfo}<br/>` +
        `左中=(${d.edges_mid.left_mid.pan_deg}°, ${d.edges_mid.left_mid.tilt_deg}°) · 近中=(${d.edges_mid.near_mid.pan_deg}°, ${d.edges_mid.near_mid.tilt_deg}°)` +
        swapWarn;
      renderArena();
    } catch (e) {
      $("fitResult").innerHTML = `<span style="color:#b42318">求解失败：${escapeHtml(e.message)}</span>`;
    }
  }

  function recordPoint(idx) {
    state.calPoints[idx].pan_deg = Number(state.gimbal.pan_deg.toFixed(2));
    state.calPoints[idx].tilt_deg = Number(state.gimbal.tilt_deg.toFixed(2));
    state.activeCpIdx = (idx + 1) % state.calPoints.length;
    renderControlPoints();
    renderArena();
    autoSolveHomography();
  }

  function renderControlPoints() {
    const cur = state.calPoints[state.activeCpIdx] || state.calPoints[0];
    $("recordNextBtn").textContent = `● 记录当前点（${cur.name}）`;
    $("cpList").innerHTML = state.calPoints
      .map(
        (cp, idx) => `
      <div class="pt-row ${cp.pan_deg !== null ? "done" : ""} ${idx === state.activeCpIdx ? "active-cp" : ""}" data-select-cp="${idx}">
        <span class="pt-tag" style="${cp.optional ? "background:#b36b00" : ""}">${cp.label}</span>
        <div class="pt-meta">
          <span>${cp.name}</span>
          <span class="pt-coord">${
            cp.pan_deg !== null ? `${cp.pan_deg.toFixed(1)}°, ${cp.tilt_deg.toFixed(1)}°` : "未记录"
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
      btn.onclick = () => recordPoint(Number(btn.dataset.recordCp));
    });
  }

  function renderValidationPoints() {
    $("vpList").innerHTML = state.validationPoints
      .map(
        (vp, idx) => `
      <div class="pt-row vp">
        <span class="pt-tag">${vp.label}</span>
        <div class="pt-meta">
          <span>u=${vp.u}, v=${vp.v} (${vp.x_mm}mm, ${vp.y_mm}mm)</span>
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
      inp.oninput = () => (state.validationPoints[Number(inp.dataset.vpDx)].measured_dx_mm = Number(inp.value || 0));
    });
    document.querySelectorAll("[data-vp-dy]").forEach((inp) => {
      inp.oninput = () => (state.validationPoints[Number(inp.dataset.vpDy)].measured_dy_mm = Number(inp.value || 0));
    });
    document.querySelectorAll("[data-goto-vp]").forEach((btn) => {
      btn.onclick = async () => {
        const vp = state.validationPoints[Number(btn.dataset.gotoVp)];
        try {
          if (state.homography) {
            const pt = evalHomLocal(state.homography, vp.u, vp.v);
            if (!pt) throw new Error("单应矩阵无法计算该验证点");
            const d = await api("/api/v1/gimbal/aim", { method: "POST", body: JSON.stringify({ pan_deg: pt[0], tilt_deg: pt[1] }) });
            renderStatus(d.status);
          } else {
            const d = await api("/api/v1/gimbal/goto-ground", {
              method: "POST",
              body: JSON.stringify({ x_mm: vp.x_mm, y_mm: vp.y_mm, geometry: state.geometry }),
            });
            renderStatus(d.status);
          }
        } catch (e) {
          alert(e.message);
        }
      };
    });
  }

  // --- 虚拟摇杆逻辑 ---
  const joyPad = $("joystickPad");
  const joyKnob = $("joyKnob");
  const joyMaxR = 46;

  function updateJoystickFromEvent(clientX, clientY) {
    const rect = joyPad.getBoundingClientRect();
    const cx = rect.left + rect.width / 2;
    const cy = rect.top + rect.height / 2;
    let dx = clientX - cx;
    let dy = clientY - cy;
    const dist = Math.hypot(dx, dy);
    if (dist > joyMaxR) {
      dx = (dx / dist) * joyMaxR;
      dy = (dy / dist) * joyMaxR;
    }
    joyKnob.style.transform = `translate(${dx}px, ${dy}px)`;
    const nx = dx / joyMaxR;
    const ny = -dy / joyMaxR; // up = positive tilt
    state.joyVec.x = Math.abs(nx) < 0.12 ? 0 : nx;
    state.joyVec.y = Math.abs(ny) < 0.12 ? 0 : ny;
  }

  joyPad.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    state.joyVec.active = true;
    joyPad.classList.add("dragging");
    updateJoystickFromEvent(e.clientX, e.clientY);
  });
  window.addEventListener("pointermove", (e) => {
    if (state.joyVec.active) updateJoystickFromEvent(e.clientX, e.clientY);
  });
  window.addEventListener("pointerup", () => {
    if (state.joyVec.active) {
      state.joyVec.active = false;
      state.joyVec.x = 0;
      state.joyVec.y = 0;
      joyPad.classList.remove("dragging");
      joyKnob.style.transform = "translate(0px, 0px)";
    }
  });

  // --- 中央光学靶场直接拖拽瞄准 ---
  const arenaSvg = $("arenaSvg");
  arenaSvg.addEventListener("pointerdown", (e) => {
    if (!state.gimbal.connected || !state.gimbal.calibrated) return;
    e.preventDefault();
    state.arenaDrag.active = true;
    state.arenaDrag.lastX = e.clientX;
    state.arenaDrag.lastY = e.clientY;
    state.arenaDrag.accPan = 0;
    state.arenaDrag.accTilt = 0;
  });
  window.addEventListener("pointermove", (e) => {
    if (!state.arenaDrag.active) return;
    const dx = e.clientX - state.arenaDrag.lastX;
    const dy = e.clientY - state.arenaDrag.lastY;
    state.arenaDrag.lastX = e.clientX;
    state.arenaDrag.lastY = e.clientY;
    const sens = (e.shiftKey ? 0.04 : 0.18);
    state.arenaDrag.accPan += dx * sens;
    state.arenaDrag.accTilt += -dy * sens;
  });
  window.addEventListener("pointerup", () => {
    state.arenaDrag.active = false;
  });

  // --- 65ms (~15Hz) 统一丝滑瞄准驱动循环（摇杆 + 按住键盘 + 靶场拖拽） ---
  setInterval(() => {
    let dp = 0, dt = 0;
    const mult = (state.shiftHeld ? 0.3 : 1.0) * state.speedScale;

    if (state.joyVec.active && (state.joyVec.x !== 0 || state.joyVec.y !== 0)) {
      dp += state.joyVec.x * mult * 1.4;
      dt += state.joyVec.y * mult * 1.2;
    }

    const kh = state.keysHeld;
    if (kh.has("ArrowLeft") || kh.has("KeyA")) dp -= mult;
    if (kh.has("ArrowRight") || kh.has("KeyD")) dp += mult;
    if (kh.has("ArrowUp") || kh.has("KeyW")) dt += mult;
    if (kh.has("ArrowDown") || kh.has("KeyS")) dt -= mult;

    if (Math.abs(state.arenaDrag.accPan) >= 0.2 || Math.abs(state.arenaDrag.accTilt) >= 0.2) {
      dp += state.arenaDrag.accPan;
      dt += state.arenaDrag.accTilt;
      state.arenaDrag.accPan = 0;
      state.arenaDrag.accTilt = 0;
    }

    if (Math.abs(dp) >= 0.1 || Math.abs(dt) >= 0.1) {
      sendJogFast(dp, dt);
    }
  }, 65);

  // --- 事件绑定 ---
  function switchStep(step) {
    state.step = step;
    document.querySelectorAll(".step-tab").forEach((t) => t.classList.toggle("active", Number(t.dataset.step) === step));
    document.querySelectorAll(".step-body").forEach((b) => b.classList.toggle("active", b.id === `step-${step}`));
  }
  document.querySelectorAll(".step-tab").forEach((t) => (t.onclick = () => switchStep(Number(t.dataset.step))));
  document.querySelectorAll("[data-goto-step]").forEach((b) => (b.onclick = () => switchStep(Number(b.dataset.gotoStep))));

  document.querySelectorAll("#speedModeGroup .seg-btn").forEach((btn) => {
    btn.onclick = () => {
      document.querySelectorAll("#speedModeGroup .seg-btn").forEach((x) => x.classList.remove("active"));
      btn.classList.add("active");
      state.speedScale = Number(btn.dataset.scale);
    };
  });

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
      connectWs(true);
    } catch (e) {
      alert(e.message);
    }
  };
  if ($("armBtn")) {
    $("armBtn").onclick = async () => {
      try {
        const d = await api("/api/v1/gimbal/arm", { method: "POST" });
        renderStatus(d.status);
        connectWs(true);
      } catch (e) {
        alert(e.message);
      }
    };
  }
  $("estopBtn").onclick = async () => {
    clearAllMotionInputs();
    try {
      const d = await api("/api/v1/gimbal/stop", { method: "POST" });
      renderStatus(d.status);
      if (d.device_confirmed) {
        $("fitResult").innerHTML = `<span style="color:#0b875b;font-weight:700">✓ 设备已确认 STOP（PWM 已撤去）。</span><br/>外接常亮激光头仍须物理开关断电；恢复请显式点击「重新授权 ARM」。`;
      } else {
        $("fitResult").innerHTML = `<span style="color:#b42318;font-weight:700">⚠ 已请求 STOP，但未收到设备确认（${escapeHtml(d.delivery || "timeout")}）。</span><br/>请检查串口链路并立即物理断开舵机/激光电源！`;
      }
    } catch (e) {
      $("fitResult").innerHTML = `<span style="color:#b42318;font-weight:700">⚠ 停止请求失败：${escapeHtml(e.message)}</span>`;
    }
  };
  window.addEventListener("pagehide", () => {
    clearAllMotionInputs();
    if (navigator.sendBeacon) {
      navigator.sendBeacon("/api/v1/gimbal/stop");
    }
  });
  $("dpadHomeBtn").onclick = $("qHomeBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/gimbal/home", { method: "POST" });
      renderStatus(d.status);
    } catch (e) {
      alert(e.message);
    }
  };

  $("recordNextBtn").onclick = () => recordPoint(state.activeCpIdx);
  $("applyHomogBtn").onclick = async () => {
    if (!state.homography) {
      alert("请先按顺时针录满前 4 个角点（①远左 → ②远右 → ③近右 → ④近左）");
      return;
    }
    if (!$("clearanceChk").checked) {
      alert("请先在「02 独立验收与入库」中勾选已现场确认机械间隙无干涉（clearance_verified=true）。");
      return;
    }
    try {
      const d = await api("/api/v1/gimbal/apply-homography", {
        method: "POST",
        body: JSON.stringify({
          homography: state.homography,
          clearance_verified: true,
          allow_unverified_preview: true,
        }),
      });
      renderStatus(d.status);
      $("fitResult").innerHTML =
        `<span style="color:#0b875b;font-weight:700">✓ 设备已确认接收 3×3 单应矩阵（临时预览模式）</span><br/>` +
        `请前往「02 独立验收与入库」完成 2 点误差校验后正式激活。`;
    } catch (e) {
      alert(e.message);
    }
  };
  $("drawCalSqBtn").onclick = $("qSquareBtn").onclick = () =>
    api("/api/v1/gimbal/square", { method: "POST", body: JSON.stringify({ laps: 1 }) }).catch((e) => alert(e.message));
  $("qCornersBtn").onclick = () => api("/api/v1/gimbal/corners", { method: "POST" }).catch((e) => alert(e.message));
  $("qStartBtn").onclick = () => api("/api/v1/gimbal/start", { method: "POST" }).catch((e) => alert(e.message));

  $("speedSlider").oninput = () => ($("speedVal").textContent = `${$("speedSlider").value} °/s`);
  $("applySpeedBtn").onclick = () =>
    api("/api/v1/gimbal/sqspeed", { method: "POST", body: JSON.stringify({ deg_s: Number($("speedSlider").value) }) }).catch((e) => alert(e.message));
  $("refreshHistBtn").onclick = refreshHistory;

  $("validateBtn").onclick = async () => {
    try {
      const d = await api("/api/v1/calibration/validate", {
        method: "POST",
        body: JSON.stringify({ validation_points: state.validationPoints }),
      });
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
    const corners4 = state.calPoints.slice(0, 4).map((p) => ({
      label: p.label,
      x_mm: p.x_mm,
      y_mm: p.y_mm,
      pan_deg: p.pan_deg ?? 0,
      tilt_deg: p.tilt_deg ?? 0,
    }));
    try {
      const d = await api("/api/v1/calibration/save", {
        method: "POST",
        body: JSON.stringify({
          geometry: state.geometry,
          control_points: corners4,
          validation_points: state.validationPoints,
          homography: state.homography,
          clearance_verified: $("clearanceChk").checked,
          activate: true,
          apply_to_device: false,
        }),
      });
      if (state.homography && d.is_active && state.gimbal.connected && $("clearanceChk").checked) {
        await api("/api/v1/gimbal/apply-homography", {
          method: "POST",
          body: JSON.stringify({
            homography: state.homography,
            clearance_verified: true,
            cal_id: d.cal_id,
          }),
        });
      }
      state.lastSavedPkg = { ...d.package, homography: state.homography };
      $("valResult").className = "val-result " + (d.package.validation_passed ? "res-pass" : "res-fail");
      $("valResult").innerHTML =
        `已保存 cal_id #${d.cal_id} (${d.is_active ? "已激活" : "未激活"})<br/>` +
        `RMSE = ${d.package.validation_rmse_mm} mm / Max = ${d.package.validation_max_err_mm} mm`;
      await refreshHistory();
    } catch (e) {
      alert(e.message);
    }
  };

  $("exportJsonBtn").onclick = () => {
    const pkg = state.lastSavedPkg || {
      schema_version: "1.0",
      homography: state.homography,
      control_points: state.calPoints,
      validation_points: state.validationPoints,
    };
    const blob = new Blob([JSON.stringify(pkg, null, 2)], { type: "application/json" });
    const a = document.createElement("a");
    a.href = URL.createObjectURL(blob);
    a.download = `thermo_owl_cal_${pkg.cal_id || "draft"}.json`;
    a.click();
  };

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

  // 键盘按住连发 + 空格录点 + ESC 急停
  document.addEventListener("keydown", (e) => {
    if (e.key === "Shift") state.shiftHeld = true;
    if (["INPUT", "TEXTAREA", "SELECT"].includes(document.activeElement.tagName)) return;
    if (e.key === "Escape") {
      $("estopBtn").click();
      return;
    }
    if (e.code === "Space" && state.step === 1) {
      e.preventDefault();
      if (!e.repeat) recordPoint(state.activeCpIdx);
      return;
    }
    if (["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown", "KeyW", "KeyA", "KeyS", "KeyD"].includes(e.code)) {
      e.preventDefault();
      state.keysHeld.add(e.code);
    }
  });
  document.addEventListener("keyup", (e) => {
    if (e.key === "Shift") state.shiftHeld = false;
    state.keysHeld.delete(e.code);
  });
  window.addEventListener("blur", () => {
    state.keysHeld.clear();
    state.shiftHeld = false;
  });

  renderControlPoints();
  renderValidationPoints();
  renderArena();
  refreshPorts();
  refreshHistory();
  connectWs();
  poll();
  setInterval(poll, 600);
})();
