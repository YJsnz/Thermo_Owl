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
    const py = 240 - (tilt_deg / 55) * 195;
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
      // 绘制透视校正 7x7 网格点
      for (let r = 0; r < 7; r++) {
        const v = r / 6;
        for (let c = 0; c < 7; c++) {
          const u = c / 6;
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

  async function loadSavedCalibration(calId, applyNow) {
    try {
      const pkg = await api(`/api/v1/calibration/versions/${calId}`);
      if (pkg.geometry) {
        state.geometry = { ...state.geometry, ...pkg.geometry };
      }
      if (Array.isArray(pkg.control_points)) {
        pkg.control_points.forEach((cp, idx) => {
          const target =
            state.calPoints.find((p) => cp.label && p.label === cp.label) ||
            state.calPoints[idx];
          if (target && typeof cp.pan_deg === "number" && typeof cp.tilt_deg === "number") {
            target.pan_deg = cp.pan_deg;
            target.tilt_deg = cp.tilt_deg;
          }
        });
      }
      state.homography = pkg.homography || null;
      state.lastSavedPkg = pkg;
      renderControlPoints();
      renderArena();
      if (!state.homography) {
        await autoSolveHomography();
      }
      if ($("fitResult")) {
        $("fitResult").innerHTML = `<span style="color:#0b875b;font-weight:700">✓ 已从 SQLite 载入标定版本 cal_id #${calId}</span>`;
      }
      if (applyNow) {
        let d;
        if (state.homography) {
          d = await api("/api/v1/gimbal/apply-homography", {
            method: "POST",
            body: JSON.stringify({ homography: state.homography, cal_id: calId, clearance_verified: true }),
          });
        } else {
          d = await api("/api/v1/gimbal/apply-geometry", {
            method: "POST",
            body: JSON.stringify({ geometry: state.geometry, cal_id: calId, clearance_verified: true }),
          });
        }
        renderStatus(d.status);
        if ($("fitResult")) {
          $("fitResult").innerHTML = `<span style="color:#0b875b;font-weight:700">✓ 已载入并下发 SQLite 标定版本 cal_id #${calId}</span>`;
        }
      }
    } catch (err) {
      alert(err.message);
    }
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
        <div class="btn-row" style="margin-top:6px;">
          <button class="btn btn-ghost btn-xs" style="flex:1" data-load-cal="${v.cal_id}">载入参数</button>
          <button class="btn btn-accent btn-xs" style="flex:1" data-apply-cal="${v.cal_id}">载入并下发</button>
        </div>
      </div>`
      )
      .join("");
    box.querySelectorAll("[data-load-cal]").forEach((btn) => {
      btn.onclick = () => loadSavedCalibration(Number(btn.dataset.loadCal), false);
    });
    box.querySelectorAll("[data-apply-cal]").forEach((btn) => {
      btn.onclick = () => loadSavedCalibration(Number(btn.dataset.applyCal), true);
    });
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

  // --- GD60914F 实时物温 / 峰值追踪 / 激光-红外偏角补偿 ---
  const irState = {
    t_obj_c: null,
    t_amb_c: null,
    valid: false,
    peak_c: null,
    peak_pan: null,
    peak_tilt: null,
    laser_pan: null,
    laser_tilt: null,
    offset_pan_deg: -1.0,
    offset_tilt_deg: 0.3,
    offset_dirty: false,
    pending: false,
  };

  function fmtSigned(v) {
    return `${v >= 0 ? "+" : ""}${v.toFixed(2)}°`;
  }

  function renderIr() {
    if ($("valIrObj")) $("valIrObj").textContent = irState.valid && irState.t_obj_c !== null ? `${irState.t_obj_c.toFixed(1)}°C` : "--.-°C";
    if ($("valIrAmb")) $("valIrAmb").textContent = irState.valid && irState.t_amb_c !== null ? `${irState.t_amb_c.toFixed(1)}°C` : "--.-°C";
    if ($("valIrPeak")) $("valIrPeak").textContent = irState.peak_c !== null ? `${irState.peak_c.toFixed(1)}°C` : "--.-°C";
    if ($("irOffsetInfo")) {
      const lp = irState.laser_pan !== null ? `激光(${irState.laser_pan.toFixed(1)},${irState.laser_tilt.toFixed(1)}) ` : "";
      const pp = irState.peak_pan !== null ? `峰值(${irState.peak_pan.toFixed(1)},${irState.peak_tilt.toFixed(1)}) ` : "";
      $("irOffsetInfo").textContent = `${lp}${pp}补偿 Δpan=${fmtSigned(irState.offset_pan_deg)} Δtilt=${fmtSigned(irState.offset_tilt_deg)}`;
    }
  }

  async function pollIr() {
    if (!state.gimbal.connected || irState.pending) return;
    irState.pending = true;
    try {
      const d = await api("/api/v1/gimbal/ir");
      irState.valid = !!d.ir_valid;
      irState.t_obj_c = d.t_obj_c;
      irState.t_amb_c = d.t_amb_c;
      if (!irState.offset_dirty && typeof d.ir_offset_pan_deg === "number") irState.offset_pan_deg = d.ir_offset_pan_deg;
      if (!irState.offset_dirty && typeof d.ir_offset_tilt_deg === "number") irState.offset_tilt_deg = d.ir_offset_tilt_deg;
      if (irState.valid && irState.t_obj_c !== null && (irState.peak_c === null || irState.t_obj_c > irState.peak_c)) {
        irState.peak_c = irState.t_obj_c;
        irState.peak_pan = typeof d.pan_deg === "number" ? d.pan_deg : state.gimbal.pan_deg;
        irState.peak_tilt = typeof d.tilt_deg === "number" ? d.tilt_deg : state.gimbal.tilt_deg;
      }
      renderIr();
    } catch {
      /* ignore transient poll failures while moving */
    } finally {
      irState.pending = false;
    }
  }

  if ($("btnIrMarkLaser")) {
    $("btnIrMarkLaser").addEventListener("click", () => {
      irState.laser_pan = state.gimbal.pan_deg;
      irState.laser_tilt = state.gimbal.tilt_deg;
      /* Clear stale peak so old readings elsewhere cannot pollute the offset calculation. */
      irState.peak_c = null;
      irState.peak_pan = null;
      irState.peak_tilt = null;
      renderIr();
    });
  }
  if ($("btnIrMarkPeak")) {
    $("btnIrMarkPeak").addEventListener("click", () => {
      const p = irState.peak_pan !== null ? irState.peak_pan : state.gimbal.pan_deg;
      const t = irState.peak_tilt !== null ? irState.peak_tilt : state.gimbal.tilt_deg;
      irState.peak_pan = p;
      irState.peak_tilt = t;
      if (irState.laser_pan !== null) {
        irState.offset_pan_deg = Math.max(-20, Math.min(20, p - irState.laser_pan));
        irState.offset_tilt_deg = Math.max(-20, Math.min(20, t - irState.laser_tilt));
        irState.offset_dirty = true;
      }
      renderIr();
    });
  }
  if ($("btnIrResetPeak")) {
    $("btnIrResetPeak").addEventListener("click", () => {
      irState.peak_c = null;
      irState.peak_pan = null;
      irState.peak_tilt = null;
      renderIr();
    });
  }
  if ($("btnIrApplyOffset")) {
    $("btnIrApplyOffset").addEventListener("click", async () => {
      try {
        await api("/api/v1/gimbal/ir-offset", {
          method: "POST",
          body: JSON.stringify({ dpan_deg: irState.offset_pan_deg, dtilt_deg: irState.offset_tilt_deg }),
        });
        irState.offset_dirty = false;
        renderIr();
      } catch (err) {
        alert(err.message);
      }
    });
  }

  // --- 实时红外热场地图（31x21 IDW + 等温线）---
  const IRONBOW_STOPS = [
    [0.0, [26, 35, 126]],
    [0.2, [106, 27, 154]],
    [0.45, [198, 40, 40]],
    [0.7, [255, 112, 67]],
    [0.88, [255, 238, 88]],
    [1.0, [255, 255, 255]],
  ];

  function ironbowColor(tNorm) {
    const x = Math.max(0, Math.min(1, tNorm));
    for (let i = 1; i < IRONBOW_STOPS.length; i++) {
      if (x <= IRONBOW_STOPS[i][0]) {
        const [p0, c0] = IRONBOW_STOPS[i - 1];
        const [p1, c1] = IRONBOW_STOPS[i];
        const f = (x - p0) / Math.max(1e-6, p1 - p0);
        const r = Math.round(c0[0] + (c1[0] - c0[0]) * f);
        const g = Math.round(c0[1] + (c1[1] - c0[1]) * f);
        const b = Math.round(c0[2] + (c1[2] - c0[2]) * f);
        return `rgb(${r},${g},${b})`;
      }
    }
    return "rgb(255,255,255)";
  }

  let thermalState = null;

  function renderThermalMap(ts) {
    const canvas = $("thermalCanvas");
    if (!canvas) return;
    const ctx = canvas.getContext("2d");
    const W = canvas.width;
    const H = canvas.height;
    const pad = 20;
    const iw = W - pad * 2;
    const ih = H - pad * 2;

    ctx.fillStyle = "#0b1322";
    ctx.fillRect(0, 0, W, H);
    ctx.strokeStyle = "rgba(148,179,255,0.22)";
    ctx.strokeRect(pad, pad, iw, ih);

    if (!ts || !ts.field) return;
    const f = ts.field;
    const tMin = f.t_min_c;
    const tMax = f.t_max_c;
    const span = tMin !== null && tMax !== null ? Math.max(0.5, tMax - tMin) : 1.0;

    if ($("thermalLegendMax")) $("thermalLegendMax").textContent = tMax !== null ? `${tMax.toFixed(1)}°C` : "--.-°C";
    if ($("thermalLegendMin")) $("thermalLegendMin").textContent = tMin !== null ? `${tMin.toFixed(1)}°C` : "--.-°C";
    if ($("thermalLegendMid")) $("thermalLegendMid").textContent = tMin !== null && tMax !== null ? `${((tMin + tMax) / 2).toFixed(1)}°C` : "--.-°C";

    if ($("thermalStats")) {
      const hs = f.hotspot ? ` · 热点 ${f.hotspot.t_obj_c.toFixed(1)}°C` : "";
      const amb = f.t_amb_c !== null ? ` · 环温 ${f.t_amb_c.toFixed(1)}°C` : "";
      const err = ts.error ? ` · 错误: ${ts.error}` : "";
      const STATUS_LABELS = {
        running: "扫描中",
        stopping: "停止中",
        completed: "已完成",
        partial: "部分有效",
        failed: "失败",
        cancelled: "已取消",
        idle: "待命",
      };
      const st = ts.running ? "扫描中" : STATUS_LABELS[ts.status] || "待命";
      const vc = typeof ts.valid_count === "number" ? ` · 有效 ${ts.valid_count}/${ts.total}` : "";
      const off = ts.use_ir_offset
        ? ` · 补偿(${Number(ts.offset_pan_deg).toFixed(2)}°,${Number(ts.offset_tilt_deg).toFixed(2)}°)`
        : " · 未补偿";
      const mpcTxt = ts.use_mpc
        ? ` · MPC${ts.mpc_summary && ts.mpc_summary.total_mpc_steps ? "(" + ts.mpc_summary.total_mpc_steps + "步)" : ""}`
        : "";
      const cov = f.coverage
        ? ` · 实测${f.coverage.measured_cells}/插值${f.coverage.interpolated_cells}/欠采${f.coverage.undersampled_cells}`
        : "";
      $("thermalStats").textContent = `${st} ${ts.done}/${ts.total}${vc} · 耗时 ${ts.elapsed_s}s${off}${mpcTxt}${cov}${hs}${amb}${err}`;
    }

    const gw = f.width;
    const gh = f.height;
    const cw = iw / gw;
    const ch = ih / gh;

    for (let gy = 0; gy < gh; gy++) {
      for (let gx = 0; gx < gw; gx++) {
        const val = f.grid[gy][gx];
        const x = pad + gx * cw;
        const y = pad + (gh - 1 - gy) * ch;
        if (val === null || val === undefined || tMin === null) {
          ctx.fillStyle = (gx + gy) % 2 === 0 ? "#101a2f" : "#0d1628";
        } else {
          ctx.fillStyle = ironbowColor((val - tMin) / span);
        }
        ctx.fillRect(x, y, cw + 0.6, ch + 0.6);
      }
    }

    // Simple isotherm contour dots along cell boundaries
    if ($("chkContours") && $("chkContours").checked && tMin !== null && tMax !== null && tMax - tMin >= 0.4) {
      ctx.strokeStyle = "rgba(10,16,30,0.65)";
      ctx.lineWidth = 1;
      for (let lvl = 1; lvl <= 4; lvl++) {
        const iso = tMin + (span * lvl) / 5;
        ctx.beginPath();
        for (let gy = 0; gy < gh - 1; gy++) {
          for (let gx = 0; gx < gw - 1; gx++) {
            const v0 = f.grid[gy][gx];
            const v1 = f.grid[gy][gx + 1];
            const v2 = f.grid[gy + 1][gx];
            if (v0 === null || v1 === null || v2 === null) continue;
            if ((v0 - iso) * (v1 - iso) <= 0 || (v0 - iso) * (v2 - iso) <= 0) {
              const x = pad + (gx + 0.5) * cw;
              const y = pad + (gh - 1.5 - gy) * ch;
              ctx.rect(x, y, 1.5, 1.5);
            }
          }
        }
        ctx.stroke();
      }
    }

    // Sample points
    const showLbl = $("chkPointLabels") && $("chkPointLabels").checked;
    (ts.points || []).forEach((pt, idx) => {
      const px = pad + pt.u * iw;
      const py = pad + (1 - pt.v) * ih;
      const isActive = ts.running && idx === ts.current_index;
      ctx.beginPath();
      ctx.arc(px, py, isActive ? 7 : 3.5, 0, Math.PI * 2);
      ctx.fillStyle = isActive ? "#00f5d4" : pt.valid ? "#ffffff" : "rgba(255,255,255,0.28)";
      ctx.fill();
      ctx.strokeStyle = "#0b1322";
      ctx.lineWidth = 1.2;
      ctx.stroke();
      if (showLbl && pt.valid && pt.t_obj_c !== null) {
        ctx.font = "10px monospace";
        ctx.fillStyle = "#ffffff";
        ctx.strokeStyle = "rgba(0,0,0,0.75)";
        ctx.lineWidth = 2.5;
        const txt = `${pt.t_obj_c.toFixed(1)}`;
        ctx.strokeText(txt, px + 5, py - 4);
        ctx.fillText(txt, px + 5, py - 4);
      }
    });

    // Hotspot crosshair
    if (f.hotspot) {
      const hx = pad + f.hotspot.u * iw;
      const hy = pad + (1 - f.hotspot.v) * ih;
      ctx.strokeStyle = "#ff2e63";
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.arc(hx, hy, 10, 0, Math.PI * 2);
      ctx.moveTo(hx - 14, hy);
      ctx.lineTo(hx + 14, hy);
      ctx.moveTo(hx, hy - 14);
      ctx.lineTo(hx, hy + 14);
      ctx.stroke();
    }
  }

  async function refreshThermalHistory() {
    const sel = $("thermalHistorySelect");
    if (!sel) return;
    try {
      const d = await api("/api/v1/thermal-scan/history");
      const scans = d.scans || [];
      if (!scans.length) {
        sel.innerHTML = `<option value="">暂无历史扫描</option>`;
        return;
      }
      sel.innerHTML = scans
        .map(
          (s) =>
            `<option value="${s.scan_id}">#${s.scan_id} ${s.mode} [${s.status || "unknown"} ${s.valid_count ?? s.done}/${s.total}] ${s.t_max_c !== null ? s.t_max_c + "°C" : "--"}</option>`
        )
        .join("");
    } catch {}
  }

  if ($("btnReplayThermal")) {
    $("btnReplayThermal").onclick = async () => {
      const sel = $("thermalHistorySelect");
      if (!sel || !sel.value) return;
      try {
        const d = await api(`/api/v1/thermal-scan/history/${sel.value}`);
        thermalState = d;
        renderThermalMap(d);
      } catch (err) {
        alert(err.message);
      }
    };
  }

  async function pollThermal() {
    const wasRunning = !!(thermalState && thermalState.running);
    try {
      const d = await api("/api/v1/thermal-scan/state");
      thermalState = d;
      renderThermalMap(d);
      if (wasRunning && !d.running) {
        refreshThermalHistory();
      }
    } catch {}
  }

  async function startCalibratedThermalScan(cornersOnly) {
    if (!state.homography) {
      alert("请先在「标定版本库」点击「载入参数」，或录满 4 角点求解 3×3 单应矩阵。");
      return;
    }
    try {
      const d = await api("/api/v1/thermal-scan/start", {
        method: "POST",
        body: JSON.stringify({
          homography: state.homography,
          cal_id: state.activeCalId || null,
          clearance_verified: $("clearanceChk") ? $("clearanceChk").checked : false,
          allow_unverified_preview: !state.activeCalId,
          rows: 7,
          cols: 7,
          use_ir_offset: $("chkIrOffset") ? $("chkIrOffset").checked : true,
          use_mpc: $("chkUseMpc") ? $("chkUseMpc").checked : false,
          corners_only: !!cornersOnly,
        }),
      });
      thermalState = d;
      renderThermalMap(d);
    } catch (err) {
      alert(err.message);
    }
  }

  if ($("btnStartThermalScan")) $("btnStartThermalScan").onclick = () => startCalibratedThermalScan(false);
  if ($("btnStopThermalScan")) {
    $("btnStopThermalScan").onclick = async () => {
      try {
        await api("/api/v1/thermal-scan/stop", { method: "POST" });
        await pollThermal();
      } catch {}
    };
  }
  if ($("qCornersBtn")) $("qCornersBtn").onclick = () => startCalibratedThermalScan(true);
  if ($("qStartBtn")) $("qStartBtn").onclick = () => startCalibratedThermalScan(false);

  renderControlPoints();
  renderValidationPoints();
  renderArena();
  renderIr();
  pollThermal();
  refreshThermalHistory();
  refreshPorts();
  refreshHistory();
  connectWs();
  poll();
  setInterval(poll, 600);
  setInterval(pollIr, 750);
  setInterval(() => {
    if (thermalState && thermalState.running) pollThermal();
  }, 650);
})();
