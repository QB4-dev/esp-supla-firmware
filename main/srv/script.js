document.addEventListener("click", event => {
	if (event.target.closest("nav a"))
		document.getElementById("menu").checked = false;
});

function tab() {
	if (location.pathname !== "/" && location.hash !== "#board" && location.hash !== "#firmware") {
		location.replace("/");
		return;
	}
	const panelId = location.hash === "#firmware" ? "firmware" : "board";
	document.querySelectorAll(".tab").forEach(panel => {
		panel.hidden = panel.id !== panelId;
	});
	return true;
}

function reset(e) {
    if (confirm("Do you want to reset the board?") == true) {
	    fetch(esp_url+"/settings?action=restart");
	    alert("Board reset - disconnected");
    }
}

function escapeHtml(value) {
	return String(value == null ? "" : value).replace(/[&<>"']/g, function(char) {
		return {"&":"&amp;", "<":"&lt;", ">":"&gt;", '"':"&quot;", "'":"&#39;"}[char];
	});
}

function getBoardName(){
	fetch(esp_url+"/supla")
	.then(r => {
		if (!r.ok) throw new Error(`Device status: HTTP ${r.status}`);
		return r.json();
	})
	.then(js => {
		if (!js.data?.name) throw new Error("Missing board name");
		document.getElementById("board-name").textContent = js.data.name;
	})
	.catch(error => {
		console.error(error);
		document.getElementById("board-name").textContent = "SUPLA";
	});
}

function getSettingsForm(){
	fetch(esp_url+"/settings")
	.then(r => r.status === 404 ? null : r.json())
	.then(js => {
		const div = document.getElementById('brd');
		if (!js) {
			div.textContent = "No board settings";
			return;
		}

		let html = `<form id="brd-form" method="post">`;
		js.data.groups.forEach((gr, i) => {
			html+=`${gr.label}:<br>`;
			html+='<small>';
			gr.settings.forEach((item, i) => {
				switch (item.type) {
					case "BOOL":
						html+=`<input type="checkbox" name="${gr.id}:${item.id}" ${item.val?"checked":''}>${item.label}<br>`;
						break;
					case "NUM":
						html+=`<span class="label-inline">${item.label}</span><input type="number" name="${gr.id}:${item.id}" min=${item.min} max=${item.max} value=${item.val} style="width:150px"><br>`;
						break;
					case "TEXT":
						html+=`<span class="label-inline">${item.label}</span><input type="text" name="${gr.id}:${item.id}" value="${escapeHtml(item.val)}" maxlength="${Math.max(0, item.len - 1)}" style="width:300px"><br>`;
						break;
					case "ONEOF":
						html+=`<span class="label-inline">${item.label}</span><select name="${gr.id}:${item.id}" style="width:160px">`;
						item.options.forEach((txt, i) => { html+=` <option value=${i} ${item.val==i?"selected":''}>${txt}</option>`;});
						html+=`</select><br>`;
						break;
					case "TIME":
						let time = String(item.hh).padStart(2,'0')+":"+String(item.mm).padStart(2,'0');
						html+=`<span class="label-inline">${item.label}</span><input type="time" name="${gr.id}:${item.id}" min="00:00" max="23:59" value="${time}" style="width:150px"/><br>`;
						break;
					case "COLOR":
						html+=`<span class="label-inline">${item.label}</span><input type="color" name="${gr.id}:${item.id}" value="${item.val}" style="width:50px"/><br>`;
						break;
					default:
						break;
				}
			});
			html+=`</small>`;
		});
		html+=`<input type="submit" value="submit"></form>`;
		html+=`<button onclick='reset()'>RESTART</button>`;

		div.innerHTML = html;
		const form = document.getElementById('brd-form');
		form.onsubmit = function(e){
			e.preventDefault();
			let data = new URLSearchParams(new FormData(this)).toString();
			fetch(esp_url+"/settings?action=set",
			{
				method: "POST",
				body: data
			})
			.then(r => r.json())
			.then(js => { alert("board config changed"); });
		};
	})
}

function appInfo(){
	fetch(esp_url+"/info")
	.then(r => r.json())
	.then(js => {
		const div = document.getElementById('app');

		let info = `
			<h6>Firmware:</h6>
			<small>project: ${js.project_name}</small><br>
			<small>version: ${js.version}</small><br>
			<small>idf_ver: ${js.idf_ver}</small><br>
			<small>bulid date: ${js.date}</small><br>
			<small>bulid time: ${js.time}</small><br>`;

		div.innerHTML = info;
	});
}

function uploadFile(event){
	event.preventDefault();
	var xhttp = new XMLHttpRequest();
	var data = new FormData(event.target);

	xhttp.onload = function() {
		if(this.status == 200){
			var js = JSON.parse(this.responseText);
			alert((js.result==='ESP_OK')?('Update success:\n\n'+js.bytes_uploaded +'b uploaded'):('Update error'));
		} else {
			alert('Request Error');
		}
		event.target.style.display = 'block';
		loadbar.style.display = 'none';
	};

	xhttp.ontimeout = function(e) {
		info.innerHTML='Error: request timed out';
		event.target.style.display = 'block';
		loadbar.style.display = 'none';
	};

	xhttp.timeout = 120000;
	xhttp.open("POST",event.target.action, true);
	loadbar.style.display = 'block';
	event.target.style.display = 'none';
	xhttp.send(data);
}
