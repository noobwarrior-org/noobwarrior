// noobWarrior - HTTP Server Base
// account.js: the profile picture part of the account settings page. The browser crops and scales
// the chosen image to a 420x420 PNG, so the server only ever stores one small, known format.
(function () {
    'use strict';

    var SIZE = 420;
    var img = document.getElementById('acct-picture');
    var file = document.getElementById('acct-picture-file');
    var removeBtn = document.getElementById('acct-picture-remove');
    var status = document.getElementById('acct-picture-status');
    if (!img || !file) return;

    var frame = img.parentNode;

    function showPicture(has) {
        img.hidden = !has;
        frame.classList.toggle('acct-picture-empty', !has);
        removeBtn.hidden = !has;
    }

    img.addEventListener('load', function () { showPicture(true); });
    img.addEventListener('error', function () { showPicture(false); });
    if (img.complete) showPicture(img.naturalWidth > 0);

    function say(text, bad) {
        status.textContent = text;
        status.classList.toggle('acct-bad', !!bad);
    }

    function reload() {
        var id = new URLSearchParams(img.src.split('?')[1]).get('id');
        img.src = '/v1/account/picture?id=' + encodeURIComponent(id) + '&t=' + Date.now();
    }

    function send(body, query) {
        return fetch('/v1/account/picture' + (query || ''), {
            method: 'POST',
            credentials: 'same-origin',
            headers: { 'Content-Type': 'image/png' },
            body: body
        }).then(function (res) {
            return res.json().catch(function () { return {}; }).then(function (data) {
                if (!res.ok) throw new Error(data.Error || ('The server answered ' + res.status + '.'));
                return data;
            });
        });
    }

    function toSquarePng(source) {
        var canvas = document.createElement('canvas');
        canvas.width = SIZE;
        canvas.height = SIZE;
        var side = Math.min(source.width, source.height);
        var ctx = canvas.getContext('2d');
        ctx.imageSmoothingQuality = 'high';
        ctx.drawImage(source, (source.width - side) / 2, (source.height - side) / 2, side, side, 0, 0, SIZE, SIZE);
        return new Promise(function (resolve, reject) {
            canvas.toBlob(function (blob) {
                if (blob) resolve(blob); else reject(new Error('Your browser could not make the picture.'));
            }, 'image/png');
        });
    }

    function loadImage(blob) {
        return new Promise(function (resolve, reject) {
            var url = URL.createObjectURL(blob);
            var image = new Image();
            image.onload = function () { URL.revokeObjectURL(url); resolve(image); };
            image.onerror = function () { URL.revokeObjectURL(url); reject(new Error('That file isn\'t a picture this browser can open.')); };
            image.src = url;
        });
    }

    file.addEventListener('change', function () {
        var chosen = file.files && file.files[0];
        file.value = '';
        if (!chosen) return;
        if (chosen.size > 20 * 1024 * 1024) {
            say('That file is too big. Pick one under 20 MB.', true);
            return;
        }
        say('Uploading...');
        loadImage(chosen).then(toSquarePng).then(function (png) {
            return send(png);
        }).then(function () {
            say('Your new picture is up.');
            reload();
        }).catch(function (err) {
            say(err.message, true);
        });
    });

    removeBtn.addEventListener('click', function () {
        say('Removing...');
        send('', '?remove=1').then(function () {
            say('Your picture is gone.');
            showPicture(false);
        }).catch(function (err) {
            say(err.message, true);
        });
    });
})();
