async function refreshStatus() {
  try {
    const res = await fetch('/api/status');
    const data = await res.json();
    document.getElementById('device-name').textContent = data.connected ? data.name : 'Déconnectée';
    document.getElementById('battery-pill').textContent = `Batterie: ${data.battery}%${data.charging ? ' ⚡' : ''}`;
    document.getElementById('dpi-pill').textContent = `DPI: ${data.dpi}`;
    document.getElementById('hz-pill').textContent = `Polling: ${data.polling_hz} Hz`;
    if (data.dpi > 0) {
      document.getElementById('dpi-slider').value = data.dpi;
      document.getElementById('dpi-input').value = data.dpi;
    }
  } catch (e) {
    console.error(e);
  }
}

document.querySelectorAll('.tab').forEach(btn => {
  btn.addEventListener('click', () => {
    document.querySelectorAll('.tab, .tab-content').forEach(el => el.classList.remove('active'));
    btn.classList.add('active');
    document.getElementById(`tab-${btn.dataset.tab}`).classList.add('active');
  });
});

const slider = document.getElementById('dpi-slider');
const input = document.getElementById('dpi-input');
slider.addEventListener('input', () => input.value = slider.value);
input.addEventListener('input', () => slider.value = input.value);

async function setDpi(val) {
  await fetch(`/api/dpi?value=${val}`, { method: 'POST' });
  refreshStatus();
}

document.getElementById('btn-apply-dpi').addEventListener('click', () => setDpi(input.value));
document.querySelectorAll('[data-dpi]').forEach(b => b.addEventListener('click', () => setDpi(b.dataset.dpi)));

refreshStatus();
setInterval(refreshStatus, 3000);
