(function () {
    "use strict";

    var VERT_SRC = [
        "attribute vec3 aPos;",
        "attribute vec3 aNormal;",
        "attribute vec2 aUv;",
        "attribute vec3 aColor;",
        "uniform mat4 uMvp;",
        "uniform mat4 uWorld;",
        "uniform mat3 uNormalMat;",
        "varying vec3 vNormal;",
        "varying vec3 vWorld;",
        "varying vec2 vUv;",
        "varying vec3 vColor;",
        "void main() {",
        "    gl_Position = uMvp * vec4(aPos, 1.0);",
        "    vNormal = uNormalMat * aNormal;",
        "    vWorld = (uWorld * vec4(aPos, 1.0)).xyz;",
        "    vUv = aUv;",
        "    vColor = aColor;",
        "}"
    ].join("\n");

    var FRAG_SRC = [
        "precision highp float;",
        "varying vec3 vNormal;",
        "varying vec3 vWorld;",
        "varying vec2 vUv;",
        "varying vec3 vColor;",
        "uniform vec3 uColor;",
        "uniform float uOpacity;",
        "uniform int uMode;",
        "uniform sampler2D uTex;",
        "uniform int uUnlit;",
        "uniform int uBlend;",
        "uniform vec3 uAmbient;",
        "uniform vec3 uSunColor;",
        "uniform vec3 uSunDir;",
        "uniform vec3 uCamPos;",
        "uniform vec2 uUvScale;",
        "uniform vec2 uUvOffset;",
        "void main() {",
        "    vec3 base = uColor * vColor;",
        "    float alpha = uOpacity;",
        "    if (uMode != 0) {",
        "        vec4 t = texture2D(uTex, vUv * uUvScale + uUvOffset);",
        "        if (uMode == 2) {",
        "            base = mix(base, t.rgb, t.a);",
        "        } else if (uMode == 4) {",
        "            base *= t.rgb * 2.0;",
        "        } else {",
        "            base *= t.rgb;",
        "            alpha *= t.a;",
        "        }",
        "    }",
        "    vec3 color = base;",
        "    if (uUnlit == 0) {",
        "        vec3 n = normalize(vNormal);",
        "        vec3 toEye = normalize(uCamPos - vWorld);",
        "        if (dot(n, toEye) < 0.0) n = -n;",
        "        float diffuse = max(dot(n, uSunDir), 0.0);",
        "        vec3 h = normalize(toEye + uSunDir);",
        "        float spec = diffuse > 0.0 ? 0.12 * pow(max(dot(n, h), 0.0), 24.0) : 0.0;",
        "        color = base * (uAmbient + uSunColor * diffuse) + vec3(spec);",
        "    }",
        "    color = min(color, vec3(1.0));",
        "    if (uBlend == 0) {",
        "        if (alpha < 0.5) discard;",
        "        gl_FragColor = vec4(color, 1.0);",
        "    } else {",
        "        if (alpha < 0.004) discard;",
        "        gl_FragColor = vec4(color * alpha, alpha);",
        "    }",
        "}"
    ].join("\n");

    var RAD = Math.PI / 180.0;
    var DEFAULT_YAW = -153.659;
    var DEFAULT_PITCH = -23.927;
    var DEFAULT_FOV = 70.0;

    function decodeBase64(b64) {
        var bin = atob(b64);
        var len = bin.length;
        var out = new Uint8Array(len);
        for (var i = 0; i < len; i++) out[i] = bin.charCodeAt(i);
        return out.buffer;
    }

    function mulMat4(a, b) {
        var out = new Float32Array(16);
        for (var c = 0; c < 4; c++) {
            var b0 = b[c * 4], b1 = b[c * 4 + 1], b2 = b[c * 4 + 2], b3 = b[c * 4 + 3];
            out[c * 4]     = a[0] * b0 + a[4] * b1 + a[8]  * b2 + a[12] * b3;
            out[c * 4 + 1] = a[1] * b0 + a[5] * b1 + a[9]  * b2 + a[13] * b3;
            out[c * 4 + 2] = a[2] * b0 + a[6] * b1 + a[10] * b2 + a[14] * b3;
            out[c * 4 + 3] = a[3] * b0 + a[7] * b1 + a[11] * b2 + a[15] * b3;
        }
        return out;
    }

    function perspectiveMat4(fovRad, aspect, near, far) {
        var f = 1.0 / Math.tan(fovRad * 0.5);
        var nf = 1.0 / (near - far);
        var m = new Float32Array(16);
        m[0] = f / aspect;
        m[5] = f;
        m[10] = (far + near) * nf;
        m[11] = -1.0;
        m[14] = 2.0 * far * near * nf;
        return m;
    }

    function orientRot(pitchDeg, yawDeg) {
        var px = pitchDeg * RAD, py = yawDeg * RAD;
        var cx = Math.cos(px), sx = Math.sin(px);
        var cy = Math.cos(py), sy = Math.sin(py);
        // R = Ry(yaw) * Rx(pitch), columns = right, up, back (-look)
        return {
            right: [cy, 0, -sy],
            up:    [sy * sx, cx, cy * sx],
            back:  [sy * cx, -sx, cy * cx]
        };
    }

    function viewMat4(rot, pos) {
        var r = rot.right, u = rot.up, b = rot.back;
        var m = new Float32Array(16);
        m[0] = r[0]; m[4] = r[1]; m[8]  = r[2]; m[12] = -(r[0] * pos[0] + r[1] * pos[1] + r[2] * pos[2]);
        m[1] = u[0]; m[5] = u[1]; m[9]  = u[2]; m[13] = -(u[0] * pos[0] + u[1] * pos[1] + u[2] * pos[2]);
        m[2] = b[0]; m[6] = b[1]; m[10] = b[2]; m[14] = -(b[0] * pos[0] + b[1] * pos[1] + b[2] * pos[2]);
        m[15] = 1.0;
        return m;
    }

    function normalize3(v) {
        var len = Math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return len > 1e-6 ? [v[0] / len, v[1] / len, v[2] / len] : [0, 1, 0];
    }

    function isPow2(v) {
        return (v & (v - 1)) === 0;
    }

    function nextPow2(v) {
        var p = 1;
        while (p < v) p <<= 1;
        return p;
    }

    function compileShader(gl, type, src) {
        var s = gl.createShader(type);
        gl.shaderSource(s, src);
        gl.compileShader(s);
        if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {
            gl.deleteShader(s);
            return null;
        }
        return s;
    }

    function createProgram(gl) {
        var vs = compileShader(gl, gl.VERTEX_SHADER, VERT_SRC);
        var fs = compileShader(gl, gl.FRAGMENT_SHADER, FRAG_SRC);
        if (!vs || !fs) return null;
        var prog = gl.createProgram();
        gl.attachShader(prog, vs);
        gl.attachShader(prog, fs);
        gl.bindAttribLocation(prog, 0, "aPos");
        gl.bindAttribLocation(prog, 1, "aNormal");
        gl.bindAttribLocation(prog, 2, "aUv");
        gl.bindAttribLocation(prog, 3, "aColor");
        gl.linkProgram(prog);
        gl.deleteShader(vs);
        gl.deleteShader(fs);
        if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
            gl.deleteProgram(prog);
            return null;
        }
        return prog;
    }

    var glChecked = false;
    var glAvailable = false;

    function isWebGlSupported() {
        if (glChecked) return glAvailable;
        glChecked = true;
        try {
            var c = document.createElement("canvas");
            var ctx = c.getContext("webgl") || c.getContext("experimental-webgl");
            glAvailable = !!ctx;
            if (ctx) {
                var ext = ctx.getExtension("WEBGL_lose_context");
                if (ext) ext.loseContext();
            }
        } catch (e) {
            glAvailable = false;
        }
        return glAvailable;
    }

    function mount(container, opts) {
        if (!container) return null;
        opts = opts || {};
        var urls = (opts.sceneUrls || []).slice();
        var method = opts.method || "GET";
        var imgEl = opts.imgEl || container.querySelector("img");
        var want3d = opts.defaultMode !== "2d" && isWebGlSupported();

        container.classList.add("nw-av3d-host");

        var canvas = document.createElement("canvas");
        canvas.className = "nw-av3d-canvas";
        canvas.hidden = !want3d;
        container.appendChild(canvas);

        var statusEl = document.createElement("div");
        statusEl.className = "nw-av3d-status";
        statusEl.hidden = true;
        container.appendChild(statusEl);

        var controls = document.createElement("div");
        controls.className = "nw-av3d-controls";

        var resetBtn = document.createElement("button");
        resetBtn.type = "button";
        resetBtn.className = "nw-av3d-btn nw-av3d-reset";
        resetBtn.textContent = "Reset";
        resetBtn.title = "Reset camera";
        resetBtn.hidden = true;
        controls.appendChild(resetBtn);

        var toggleBtn = document.createElement("button");
        toggleBtn.type = "button";
        toggleBtn.className = "nw-av3d-btn nw-av3d-toggle";
        toggleBtn.textContent = want3d ? "2D" : "3D";
        toggleBtn.title = want3d ? "Switch to 2D image" : "Switch to 3D view";
        toggleBtn.setAttribute("aria-pressed", want3d ? "true" : "false");
        if (!isWebGlSupported()) toggleBtn.hidden = true;
        controls.appendChild(toggleBtn);
        container.appendChild(controls);

        var gl = null;
        var prog = null;
        var u = null;
        var extUint = null;
        var gpuMeshes = [];
        var gpuTex = [];
        var sceneData = null;

        var mode = want3d ? "3d" : "2d";
        var yaw = DEFAULT_YAW;
        var pitch = DEFAULT_PITCH;
        var focus = [0, 0, 0];
        var baseDistance = 8.0;
        var distance = 8.0;
        var radius = 3.0;
        var userMoved = false;
        var dirty = false;
        var rafId = 0;
        var loadSeq = 0;
        var lastBody = null;
        var destroyed = false;

        function clearGpuResources() {
            if (!gl) return;
            for (var i = 0; i < gpuMeshes.length; i++) {
                if (gpuMeshes[i].vbo) gl.deleteBuffer(gpuMeshes[i].vbo);
                if (gpuMeshes[i].ibo) gl.deleteBuffer(gpuMeshes[i].ibo);
            }
            for (var j = 0; j < gpuTex.length; j++) {
                if (gpuTex[j] && gpuTex[j].tex) gl.deleteTexture(gpuTex[j].tex);
            }
            gpuMeshes = [];
            gpuTex = [];
        }

        function ensureGl() {
            if (gl) return true;
            gl = canvas.getContext("webgl", {
                alpha: true,
                antialias: true,
                premultipliedAlpha: true,
                preserveDrawingBuffer: true
            }) || canvas.getContext("experimental-webgl", {
                alpha: true,
                antialias: true,
                premultipliedAlpha: true,
                preserveDrawingBuffer: true
            });
            if (!gl) return false;
            extUint = gl.getExtension("OES_element_index_uint");
            prog = createProgram(gl);
            if (!prog) {
                gl = null;
                return false;
            }
            u = {
                Mvp: gl.getUniformLocation(prog, "uMvp"),
                World: gl.getUniformLocation(prog, "uWorld"),
                NormalMat: gl.getUniformLocation(prog, "uNormalMat"),
                Color: gl.getUniformLocation(prog, "uColor"),
                Opacity: gl.getUniformLocation(prog, "uOpacity"),
                Mode: gl.getUniformLocation(prog, "uMode"),
                Tex: gl.getUniformLocation(prog, "uTex"),
                Unlit: gl.getUniformLocation(prog, "uUnlit"),
                Blend: gl.getUniformLocation(prog, "uBlend"),
                Ambient: gl.getUniformLocation(prog, "uAmbient"),
                SunColor: gl.getUniformLocation(prog, "uSunColor"),
                SunDir: gl.getUniformLocation(prog, "uSunDir"),
                CamPos: gl.getUniformLocation(prog, "uCamPos"),
                UvScale: gl.getUniformLocation(prog, "uUvScale"),
                UvOffset: gl.getUniformLocation(prog, "uUvOffset")
            };
            return true;
        }

        function computeDefaultDistance() {
            var rect = container.getBoundingClientRect();
            var aspect = rect.height > 0 ? Math.max(rect.width, 1) / rect.height : 1.0;
            var halfFov = DEFAULT_FOV * RAD * 0.5;
            if (aspect < 1.0) halfFov = Math.atan(Math.tan(halfFov) * aspect);
            return Math.max(radius / Math.tan(halfFov), 1.5);
        }

        function syncCanvasSize() {
            if (!gl) return false;
            var rect = container.getBoundingClientRect();
            var dpr = Math.min(window.devicePixelRatio || 1, 2);
            var w = Math.max(1, Math.round(rect.width * dpr));
            var h = Math.max(1, Math.round(rect.height * dpr));
            if (canvas.width !== w || canvas.height !== h) {
                canvas.width = w;
                canvas.height = h;
                if (!userMoved && sceneData) {
                    baseDistance = computeDefaultDistance();
                    distance = baseDistance;
                }
                return true;
            }
            return false;
        }

        function scheduleDraw() {
            if (destroyed || mode !== "3d" || !sceneData) return;
            dirty = true;
            if (!rafId) {
                rafId = requestAnimationFrame(function () {
                    rafId = 0;
                    if (dirty) {
                        dirty = false;
                        draw();
                    }
                });
            }
        }

        function uploadTexture(idx, dataUri, seq) {
            var img = new Image();
            img.onload = function () {
                if (destroyed || seq !== loadSeq || !gl) return;
                var tex = gl.createTexture();
                gl.bindTexture(gl.TEXTURE_2D, tex);
                var src = img;
                var pow2 = isPow2(img.width) && isPow2(img.height);
                gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
                gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, src);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
                gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
                gpuTex[idx] = { tex: tex, img: img, pow2: pow2, repeatTex: null };
                scheduleDraw();
            };
            img.src = dataUri;
        }

        function getTiledTexture(entry) {
            if (entry.pow2) return entry.tex;
            if (entry.repeatTex) return entry.repeatTex;
            // WebGL 1 requires power-of-two dimensions for REPEAT wrap mode.
            var w = Math.min(1024, nextPow2(entry.img.width));
            var h = Math.min(1024, nextPow2(entry.img.height));
            var tmp = document.createElement("canvas");
            tmp.width = w;
            tmp.height = h;
            tmp.getContext("2d").drawImage(entry.img, 0, 0, w, h);
            var tex = gl.createTexture();
            gl.bindTexture(gl.TEXTURE_2D, tex);
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, tmp);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.REPEAT);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.REPEAT);
            entry.repeatTex = tex;
            return tex;
        }

        function uploadScene(data, seq) {
            if (!ensureGl()) {
                fallback2D();
                return;
            }
            clearGpuResources();
            sceneData = data;

            var bmin = data.bounds.min, bmax = data.bounds.max;
            focus = [
                (bmin[0] + bmax[0]) * 0.5,
                (bmin[1] + bmax[1]) * 0.5,
                (bmin[2] + bmax[2]) * 0.5
            ];
            var sx = bmax[0] - bmin[0], sy = bmax[1] - bmin[1], sz = bmax[2] - bmin[2];
            radius = Math.max(Math.sqrt(sx * sx + sy * sy + sz * sz) * 0.5, 0.5);
            baseDistance = computeDefaultDistance();
            if (!userMoved) {
                yaw = DEFAULT_YAW;
                pitch = DEFAULT_PITCH;
                distance = baseDistance;
            }

            var meshes = data.meshes || [];
            for (var i = 0; i < meshes.length; i++) {
                var m = meshes[i];
                var vbo = gl.createBuffer();
                gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
                gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(decodeBase64(m.v)), gl.STATIC_DRAW);

                var ibo = gl.createBuffer();
                gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ibo);
                var use32 = !!m.i32 && !!extUint;
                var idxBuf = m.i32 ? new Uint32Array(decodeBase64(m.i)) : new Uint16Array(decodeBase64(m.i));
                gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, idxBuf, gl.STATIC_DRAW);
                gpuMeshes.push({
                    vbo: vbo,
                    ibo: ibo,
                    count: m.n,
                    indexType: use32 ? gl.UNSIGNED_INT : gl.UNSIGNED_SHORT
                });
            }

            var textures = data.textures || [];
            gpuTex = new Array(textures.length);
            for (var t = 0; t < textures.length; t++) {
                uploadTexture(t, textures[t], seq);
            }

            for (var k = 0; k < data.items.length; k++) {
                data.items[k]._world = new Float32Array(data.items[k].world);
                data.items[k]._normal = new Float32Array(data.items[k].normal);
            }

            statusEl.hidden = true;
            if (mode === "3d") {
                container.classList.add("nw-av3d-active");
                canvas.hidden = false;
                if (imgEl) imgEl.hidden = true;
                scheduleDraw();
            }
        }

        function drawItem(it, viewProj) {
            var gm = gpuMeshes[it.mesh];
            if (!gm || gm.count <= 0) return;

            var mvp = mulMat4(viewProj, it._world);
            gl.uniformMatrix4fv(u.Mvp, false, mvp);
            gl.uniformMatrix4fv(u.World, false, it._world);
            gl.uniformMatrix3fv(u.NormalMat, false, it._normal);
            gl.uniform3f(u.Color, it.color[0], it.color[1], it.color[2]);
            gl.uniform1f(u.Opacity, it.opacity);
            gl.uniform1i(u.Unlit, it.unlit ? 1 : 0);
            gl.uniform2f(u.UvScale, it.uvScale[0], it.uvScale[1]);
            gl.uniform2f(u.UvOffset, it.uvOffset[0], it.uvOffset[1]);

            var modeVal = it.mode;
            if (modeVal !== 0) {
                var entry = gpuTex[it.tex];
                if (entry && entry.tex) {
                    var tex = it.tile ? getTiledTexture(entry) : entry.tex;
                    gl.bindTexture(gl.TEXTURE_2D, tex);
                    if (entry.pow2) {
                        var wrap = it.tile ? gl.REPEAT : gl.CLAMP_TO_EDGE;
                        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, wrap);
                        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, wrap);
                    }
                } else {
                    modeVal = 0;
                }
            }
            gl.uniform1i(u.Mode, modeVal);

            gl.bindBuffer(gl.ARRAY_BUFFER, gm.vbo);
            gl.enableVertexAttribArray(0);
            gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 44, 0);
            gl.enableVertexAttribArray(1);
            gl.vertexAttribPointer(1, 3, gl.FLOAT, false, 44, 12);
            gl.enableVertexAttribArray(2);
            gl.vertexAttribPointer(2, 2, gl.FLOAT, false, 44, 24);
            gl.enableVertexAttribArray(3);
            gl.vertexAttribPointer(3, 3, gl.FLOAT, false, 44, 32);
            gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, gm.ibo);
            gl.drawElements(gl.TRIANGLES, gm.count, gm.indexType, 0);
        }

        function draw() {
            if (!gl || !prog || !sceneData || mode !== "3d") return;
            syncCanvasSize();

            gl.viewport(0, 0, canvas.width, canvas.height);
            gl.clearColor(0, 0, 0, 0);
            gl.depthMask(true);
            gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
            gl.enable(gl.DEPTH_TEST);
            gl.disable(gl.CULL_FACE);
            gl.useProgram(prog);
            gl.activeTexture(gl.TEXTURE0);
            gl.uniform1i(u.Tex, 0);

            var rot = orientRot(pitch, yaw);
            // LookVector = -back, so camera position = focus + back * distance.
            var camPos = [
                focus[0] + rot.back[0] * distance,
                focus[1] + rot.back[1] * distance,
                focus[2] + rot.back[2] * distance
            ];
            var far = distance + radius * 1.5 + 1.0;
            var near = distance > radius ? Math.max(0.05, (distance - radius) * 0.5) : 0.1;
            near = Math.min(near, far * 0.5);
            var aspect = canvas.width / Math.max(canvas.height, 1);

            var view = viewMat4(rot, camPos);
            var proj = perspectiveMat4(DEFAULT_FOV * RAD, aspect, near, far);
            var viewProj = mulMat4(proj, view);

            var l = sceneData.lighting;
            gl.uniform3f(u.Ambient, l.ambient[0], l.ambient[1], l.ambient[2]);
            gl.uniform3f(u.SunColor, l.sunColor[0], l.sunColor[1], l.sunColor[2]);
            var sunDir;
            if (l.sunFollowsCamera) {
                sunDir = normalize3([
                    rot.back[0] * 0.55 - rot.right[0] * 0.35,
                    rot.back[1] * 0.55 + 0.75 - rot.right[1] * 0.35,
                    rot.back[2] * 0.55 - rot.right[2] * 0.35
                ]);
            } else {
                sunDir = l.sunDir;
            }
            gl.uniform3f(u.SunDir, sunDir[0], sunDir[1], sunDir[2]);
            gl.uniform3f(u.CamPos, camPos[0], camPos[1], camPos[2]);

            var items = sceneData.items || [];
            var translucent = [];
            gl.depthFunc(gl.LESS);
            gl.disable(gl.BLEND);
            gl.uniform1i(u.Blend, 0);

            for (var i = 0; i < items.length; i++) {
                var it = items[i];
                if (it.translucent) {
                    var dx = it.center[0] - camPos[0];
                    var dy = it.center[1] - camPos[1];
                    var dz = it.center[2] - camPos[2];
                    translucent.push({ d: dx * dx + dy * dy + dz * dz, it: it });
                    continue;
                }
                drawItem(it, viewProj);
            }

            if (translucent.length > 0) {
                translucent.sort(function (a, b) { return b.d - a.d; });
                gl.enable(gl.BLEND);
                gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
                gl.depthMask(false);
                gl.depthFunc(gl.LEQUAL);
                gl.uniform1i(u.Blend, 1);
                for (var t = 0; t < translucent.length; t++) {
                    drawItem(translucent[t].it, viewProj);
                }
                gl.depthMask(true);
                gl.disable(gl.BLEND);
            }
        }

        function fallback2D() {
            mode = "2d";
            container.classList.remove("nw-av3d-active");
            canvas.hidden = true;
            statusEl.hidden = true;
            resetBtn.hidden = true;
            toggleBtn.textContent = "3D";
            toggleBtn.title = "Switch to 3D view";
            toggleBtn.setAttribute("aria-pressed", "false");
            if (imgEl) imgEl.hidden = false;
            if (opts.onModeChange) opts.onModeChange("2d");
        }

        function setMode(next) {
            if (next === "3d" && !isWebGlSupported()) {
                fallback2D();
                return;
            }
            mode = next;
            var is3d = mode === "3d";
            toggleBtn.textContent = is3d ? "2D" : "3D";
            toggleBtn.title = is3d ? "Switch to 2D image" : "Switch to 3D view";
            toggleBtn.setAttribute("aria-pressed", is3d ? "true" : "false");
            resetBtn.hidden = !is3d || !userMoved;
            if (is3d) {
                if (sceneData) {
                    container.classList.add("nw-av3d-active");
                    canvas.hidden = false;
                    if (imgEl) imgEl.hidden = true;
                    scheduleDraw();
                } else {
                    load(lastBody);
                }
            } else {
                container.classList.remove("nw-av3d-active");
                canvas.hidden = true;
                statusEl.hidden = true;
                if (imgEl) imgEl.hidden = false;
            }
            if (opts.onModeChange) opts.onModeChange(mode);
        }

        function resetView() {
            yaw = DEFAULT_YAW;
            pitch = DEFAULT_PITCH;
            baseDistance = computeDefaultDistance();
            distance = baseDistance;
            userMoved = false;
            resetBtn.hidden = true;
            scheduleDraw();
        }

        function load(bodyObj) {
            lastBody = bodyObj || null;
            if (mode !== "3d" || !urls.length) return;
            var seq = ++loadSeq;
            if (!sceneData) {
                statusEl.textContent = "Loading 3D...";
                statusEl.hidden = false;
            }
            var attempt = function () {
                var init = { method: method, credentials: "same-origin" };
                if (method === "POST") {
                    init.headers = { "Content-Type": "application/json" };
                    init.body = JSON.stringify(bodyObj || {});
                }
                return fetch(urls[0], init).then(function (r) {
                    if (r.status === 404 && urls.length > 1) {
                        urls.shift();
                        return attempt();
                    }
                    if (!r.ok) throw new Error("scene failed");
                    return r.json();
                });
            };
            attempt().then(function (data) {
                if (destroyed || seq !== loadSeq) return;
                uploadScene(data, seq);
            }).catch(function () {
                if (destroyed || seq !== loadSeq) return;
                if (!sceneData) fallback2D();
            });
        }

        // Orbit and zoom interaction
        var dragging = false;
        var pointerId = -1;
        var lastX = 0, lastY = 0;

        canvas.addEventListener("pointerdown", function (e) {
            if (e.button !== 0 && e.pointerType === "mouse") return;
            dragging = true;
            pointerId = e.pointerId;
            lastX = e.clientX;
            lastY = e.clientY;
            canvas.classList.add("nw-av3d-dragging");
            if (canvas.setPointerCapture) canvas.setPointerCapture(pointerId);
            e.preventDefault();
        });

        canvas.addEventListener("pointermove", function (e) {
            if (!dragging || e.pointerId !== pointerId) return;
            var dx = e.clientX - lastX;
            var dy = e.clientY - lastY;
            lastX = e.clientX;
            lastY = e.clientY;
            yaw -= dx * 0.65;
            pitch = Math.max(-80, Math.min(80, pitch - dy * 0.55));
            userMoved = true;
            resetBtn.hidden = false;
            scheduleDraw();
        });

        function endDrag(e) {
            if (!dragging || e.pointerId !== pointerId) return;
            dragging = false;
            canvas.classList.remove("nw-av3d-dragging");
            if (canvas.releasePointerCapture) {
                try { canvas.releasePointerCapture(pointerId); } catch (err) {}
            }
        }
        canvas.addEventListener("pointerup", endDrag);
        canvas.addEventListener("pointercancel", endDrag);

        canvas.addEventListener("wheel", function (e) {
            if (mode !== "3d") return;
            e.preventDefault();
            var factor = e.deltaY > 0 ? 1.1 : 0.9;
            distance = Math.max(radius * 0.9, Math.min(radius * 6.0, distance * factor));
            userMoved = true;
            resetBtn.hidden = false;
            scheduleDraw();
        }, { passive: false });

        canvas.addEventListener("dblclick", function (e) {
            e.preventDefault();
            resetView();
        });

        toggleBtn.addEventListener("click", function (e) {
            e.preventDefault();
            e.stopPropagation();
            setMode(mode === "3d" ? "2d" : "3d");
        });

        resetBtn.addEventListener("click", function (e) {
            e.preventDefault();
            e.stopPropagation();
            resetView();
        });

        var resizeObs = null;
        if (typeof ResizeObserver !== "undefined") {
            resizeObs = new ResizeObserver(function () {
                if (mode === "3d" && sceneData) scheduleDraw();
            });
            resizeObs.observe(container);
        }

        if (want3d && method === "GET") {
            load(null);
        }

        return {
            setMode: setMode,
            getMode: function () { return mode; },
            load: load,
            resetView: resetView,
            destroy: function () {
                destroyed = true;
                if (rafId) cancelAnimationFrame(rafId);
                if (resizeObs) resizeObs.disconnect();
                clearGpuResources();
                if (gl) {
                    var ext = gl.getExtension("WEBGL_lose_context");
                    if (ext) ext.loseContext();
                }
            }
        };
    }

    function mountAll(root) {
        var scope = root || document;
        var nodes = scope.querySelectorAll("[data-nw-avatar-3d]");
        for (var i = 0; i < nodes.length; i++) {
            var el = nodes[i];
            if (el._nwAv3dMounted) continue;
            el._nwAv3dMounted = true;
            var userId = el.getAttribute("data-nw-avatar-user");
            var handle = el.getAttribute("data-nw-avatar-handle");
            var defMode = el.getAttribute("data-nw-avatar-default") || "2d";
            var urls = [];
            if (userId) {
                urls.push("/emu/v1/render/avatar-scene?userId=" + encodeURIComponent(userId));
                urls.push("/v1/avatar/scene?userId=" + encodeURIComponent(userId));
            } else if (handle) {
                urls.push("/v1/avatar/scene?handle=" + encodeURIComponent(handle));
            }
            if (urls.length) {
                el._nwAv3d = mount(el, {
                    sceneUrls: urls,
                    method: "GET",
                    defaultMode: defMode
                });
            }
        }
        var profileHost = document.getElementById("profile-host");
        if (scope === document && profileHost && profileHost.shadowRoot) {
            mountAll(profileHost.shadowRoot);
        }
    }

    window.NwAvatar3D = {
        supported: isWebGlSupported,
        mount: mount,
        mountAll: mountAll
    };

    if (document.readyState === "loading") {
        document.addEventListener("DOMContentLoaded", function () { mountAll(document); });
    } else {
        mountAll(document);
    }
})();
