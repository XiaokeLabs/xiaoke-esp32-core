const form = document.querySelector('#install');
const loginForm = document.querySelector('#login');
const signIn = document.querySelector('#sign-in');
const workspace = document.querySelector('#workspace');
const loginStatus = document.querySelector('#login-status');
const binary = document.querySelector('#binary');
const manifest = document.querySelector('#manifest');
const pin = document.querySelector('#pin');
const packageInfo = document.querySelector('#package');
const status = document.querySelector('#status');
const progress = document.querySelector('progress');
const button = form.querySelector('button');
const maxImage = 32 * 1024 * 1024;
const maxManifest = 16 * 1024;
let selected;
let session;
let generation = 0;

// Kept in the same order as the Phase enumeration in lan_install.cpp.
const [Read, Restart, Done, Failed] = [6, 7, 8, 10];
const stages = ['', '设备正在准备', '校验 App', '准备安装空间', '写入 App', '写入资源'];
const messages = {
  origin: '请用设备 IP 打开本页。',
  manifest: '安装清单不适用于这台设备。',
  rate: '操作太快，请稍后使用设备上的新 PIN。',
  pin: 'PIN 不正确或已换码，请查看设备上的新 PIN。',
  busy: '设备忙，请稍后重试。',
  session: '登录已过期，请使用设备上的新 PIN 登录。',
  transfer: '文件上传中断，请重试。',
  range: '设备请求的文件片段不正确，请重试。',
  pending: '请先在设备上处理未完成的安装。',
  checksum: 'App BIN 与安装清单的摘要不匹配。',
  space: '设备空间不足。',
  install: '安装未完成，请检查文件和设备状态。'
};
const wait = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds));

function setStatus(text, done = false) {
  if (status.textContent !== text) status.textContent = text;
  status.toggleAttribute('data-done', done);
}

function updateButton() {
  button.disabled = !selected;
}

async function validateFiles() {
  const current = ++generation;
  const file = binary.files[0], json = manifest.files[0];
  selected = undefined;
  updateButton();
  packageInfo.hidden = true;
  if (!file || !json) return setStatus('请选择 App BIN 和安装清单。');
  if (file.size > maxImage || json.size > maxManifest) return setStatus('文件过大。');
  let meta;
  try {
    meta = JSON.parse(await json.text());
  } catch (error) {
    if (current === generation) setStatus(error instanceof SyntaxError ? '安装清单 JSON 无效。' : error.message);
    return;
  }
  if (current !== generation) return;
  if (meta?.schema_version !== 2 || !meta.install?.app || meta.size !== file.size ||
      typeof meta.name !== 'string' || !Array.isArray(meta.supported_boards))
    return setStatus('请选择社区 App 对应的安装清单和 BIN。');
  selected = {file, json};
  packageInfo.textContent = [meta.name, meta.version, meta.supported_boards.join(' / ')].join(' · ');
  packageInfo.hidden = false;
  updateButton();
  setStatus('文件已就绪。安装前，设备会校验完整 BIN 的摘要。');
}

async function call(path, {code, chunk, body} = {}) {
  const headers = {};
  if (session) headers['X-Xiaoke-Session'] = session;
  if (code) headers['X-Xiaoke-PIN'] = code;
  if (chunk !== undefined) headers['X-Xiaoke-Chunk'] = String(chunk);
  const response = await fetch('/install/' + path, {
    method: code || body ? 'POST' : 'GET', body, headers, cache: 'no-store', signal: AbortSignal.timeout(8000)
  });
  const result = await response.json();
  if (!response.ok) {
    const error = Error(messages[result.error] || messages.install);
    error.code = result.error;
    throw error;
  }
  return result;
}

async function reconnect() {
  await wait(1800);
  const deadline = Date.now() + 75000;
  while (Date.now() < deadline) {
    try {
      await call('state');
    } catch (error) {
      if (error.code === 'session') return;
    }
    await wait(1200);
  }
  throw Error('设备重启后仍无法连接。请核对设备 IP，再选择相同文件继续。');
}

async function install(release) {
  for (let attempt = 0; attempt < 2; attempt++) {
    await call('start', {body: release.json});
    for (;;) {
      const state = await call('state');
      if (state.phase === Failed) throw Error(messages[state.error] || messages.install);
      if (state.phase === Done) {
        setStatus('App 已安装。可在设备的「小壳」页面打开。', true);
        return;
      }
      if (state.phase === Restart) {
        progress.removeAttribute('value');
        setStatus('设备正在重启，已选文件会在联网后继续上传。');
        await reconnect();
        break;
      }
      progress.value = state.percent ?? 0;
      setStatus((stages[state.stage] || '安装中') + ' · ' + progress.value + '%');
      if (state.phase === Read) {
        const {offset, length, chunk} = state;
        if (![offset, length, chunk].every(Number.isSafeInteger) || offset < 0 || length < 1 ||
            chunk < 1 || length > 4096 || offset + length > release.file.size) throw Error(messages.range);
        await call('chunk', {chunk, body: release.file.slice(offset, offset + length)});
      } else {
        await wait(12);
      }
    }
  }
  throw Error('请在设备联网后用相同文件继续安装。');
}

for (const input of [binary, manifest]) {
  input.addEventListener('change', () => {
    input.parentElement.querySelector('.file-name').textContent = input.files[0]?.name ?? '未选择';
    validateFiles();
  });
}
loginForm.addEventListener('submit', async event => {
  event.preventDefault();
  const submit = event.submitter;
  if (!submit || submit.disabled) return;
  const code = pin.value;
  pin.value = '';
  pin.disabled = submit.disabled = true;
  loginStatus.textContent = '';
  try {
    ({session} = await call('login', {code}));
    signIn.hidden = true;
    workspace.hidden = false;
    binary.focus();
  } catch (error) {
    loginStatus.textContent = error.code ? error.message : '连接中断，请使用设备当前显示的 PIN 重试。';
  } finally {
    pin.disabled = submit.disabled = false;
    if (!session) pin.focus();
  }
});
form.addEventListener('submit', async event => {
  event.preventDefault();
  if (!selected || button.disabled) return;
  const release = selected;
  binary.disabled = manifest.disabled = button.disabled = true;
  progress.hidden = false;
  progress.removeAttribute('value');
  setStatus('正在连接设备…');
  try {
    await install(release);
  } catch (error) {
    if (error.code === 'session') {
      session = undefined;
      workspace.hidden = true;
      signIn.hidden = false;
      loginStatus.textContent = error.message;
      pin.focus();
    }
    setStatus(error instanceof TypeError || error.name === 'TimeoutError'
      ? '连接中断。请打开设备的当前 IP，再用相同文件重试。'
      : error.message);
  } finally {
    progress.hidden = true;
    binary.disabled = manifest.disabled = false;
    updateButton();
  }
});
