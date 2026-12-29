"""小川 P4 本地设置。由 configure.py --gui 启动，不通过网络提交资料。"""
import queue
import threading
import tkinter as tk
from tkinter import messagebox, ttk

from configure import Endpoint, Preferences, PRESETS, PROTOCOLS, STAGES, nvs_image, program


class Window:
    def __init__(self, root, port=None):
        self.root = root
        root.title("小川  /  ESP32-P4 机器人设置")
        root.protocol("WM_DELETE_WINDOW", self.close)
        self.writing = False
        self.events = queue.Queue()
        self.vars = {}
        self.secrets = []
        self.providers = []
        self.hints = []
        self.addresses = []
        self._initializing = True
        style = ttk.Style(root)
        style.theme_use("clam")
        root.configure(background="#f1f5f9")
        self.font = ("Microsoft YaHei UI", 10)
        root.option_add("*Font", self.font)
        style.configure(".", font=self.font, foreground="#172f46", background="#f1f5f9")
        style.configure("TFrame", background="#f1f5f9")
        style.configure("TNotebook", background="#f1f5f9", borderwidth=0)
        style.configure("TNotebook.Tab", padding=(15, 8), background="#e2ebf1")
        style.map("TNotebook.Tab", foreground=[("selected", "#096a60")],
                  background=[("selected", "#ffffff")])
        style.configure("Card.TFrame", background="#ffffff")
        for kind in ("TLabel", "TCheckbutton"):
            style.configure("Card." + kind, background="#ffffff", foreground="#172f46")
            style.map("Card." + kind, background=[("active", "#ffffff")])
        style.configure("Hint.TLabel", foreground="#476078", background="#ffffff")
        style.configure("Note.TLabel", foreground="#915721")
        style.configure("Headline.TLabel", font=("Microsoft YaHei UI", 16, "bold"))
        style.configure("TButton", padding=(12, 7))
        style.configure("Write.TButton", background="#096f65", foreground="#ffffff")
        style.map("Write.TButton", background=[("active", "#08584e"), ("disabled", "#799592")])
        style.configure("TEntry", padding=6, fieldbackground="#f5f8fa")
        style.configure("TCombobox", padding=5, fieldbackground="#f5f8fa")
        main = ttk.Frame(root, padding=(22, 17, 22, 18))
        main.pack(fill="both", expand=True)
        head = ttk.Frame(main)
        head.pack(fill="x", pady=(0, 14))
        ttk.Label(head, text="小川  /  机器人设置", style="Headline.TLabel").pack(side="left")
        ttk.Button(head, text="刷新", command=self.refresh_ports).pack(side="right")
        self.port = ttk.Combobox(head, width=12, exportselection=False)
        self.port.pack(side="right", padx=8)
        ttk.Label(head, text="P4 串口").pack(side="right")
        self.refresh_ports(port)
        self.tabs = ttk.Notebook(main)
        self.tabs.pack(fill="both", expand=True)
        wifi = self.tab("网络与对话")
        self.check(wifi, 0, "wifi", "启用 Wi-Fi（2.4 GHz）", False)
        self.entry(wifi, 1, "ssid", "网络名称", "")
        self.entry(wifi, 2, "password", "网络密码", "", True)
        self.check(wifi, 3, "opened", "开放网络，无需密码", False, self.toggle_open)
        self.check(wifi, 4, "cloud", "启用云端对话", False)
        self.hint(wifi, 5, "只连接 Wi-Fi 时，设备仍可本地录放。启用云端对话后，请在「对话模型」中填写密钥。")
        self.hint(wifi, 6, "网络名称可用中文。加密网络的密码为 8–63 字节，输入时保留首尾空格。")
        for i in range(3):
            self.service(i)
        device = self.tab("声音与画面")
        self.combo(device, 0, "volume", "播放音量（%）", list(range(0, 101, 5)), 55)
        self.combo(device, 1, "gain", "麦克风增益（dB）", list(range(0, 43, 6)), 24)
        self.combo(device, 2, "light", "相机亮度", list(range(1, 6)), 3)
        self.check(device, 3, "mirror", "屏幕预览左右镜像，发送的照片保留原方向", True)
        self.check(device, 4, "context", "对话时附带最近两轮文字，重启或保存设置时清空", True)
        self.hint(device, 5, "音量设为 0 会停止请求语音合成。亮度调节作用于摄像头，不改变屏幕背光。")
        self.summary = tk.StringVar(root)
        ttk.Label(main, textvariable=self.summary, foreground="#096f65").pack(anchor="w", pady=(14, 4))
        ttk.Label(main, style="Note.TLabel", text="整份覆盖设备设置，不读取原值。开发版存储明文，建议使用独立、低额度的密钥。").pack(anchor="w")
        bar = ttk.Frame(main)
        bar.pack(fill="x", pady=(15, 0))
        self.write = ttk.Button(bar, text="写入并重启 P4", style="Write.TButton", command=self.submit)
        self.write.pack(side="right")
        self.validate = ttk.Button(bar, text="仅检查配置", command=self.check_only)
        self.validate.pack(side="right", padx=10)
        ttk.Label(bar, text="写入前请关闭串口监视器").pack(side="left")
        self._initializing = False
        for v in self.vars.values():
            v.trace_add("write", self.changed)
        self.changed()
        root.update_idletasks()
        root.minsize(root.winfo_reqwidth(), root.winfo_reqheight())

    def tab(self, title):
        frame = ttk.Frame(self.tabs, style="Card.TFrame", padding=(18, 14))
        frame.columnconfigure(1, weight=1, minsize=440)
        self.tabs.add(frame, text=title)
        return frame

    def refresh_ports(self, preset=None):
        from serial.tools.list_ports import comports
        ports = [item.device for item in comports()]
        self.port.configure(values=ports)
        current = preset or self.port.get()
        self.port.set(current or ("COM5" if "COM5" in ports else ports[0] if len(ports) == 1 else ""))

    def entry(self, frame, row, key, title, initial, secret=False):
        self.vars[key] = var = tk.StringVar(self.root, value=initial)
        ttk.Label(frame, text=title, style="Card.TLabel").grid(row=row, column=0, sticky="w", padx=(0, 14))
        widget = ttk.Entry(frame, textvariable=var, width=53, exportselection=False, show="*" if secret else "")
        widget.grid(row=row, column=1, pady=5, sticky="ew")
        if secret:
            show = tk.BooleanVar(self.root, value=False)
            ttk.Checkbutton(frame, text="显示", variable=show, style="Card.TCheckbutton",
                            command=lambda: widget.configure(show="" if show.get() else "*")).grid(
                                row=row, column=2, padx=(8, 0), sticky="w")
            self.secrets.append((show, widget))
        return widget

    def check(self, frame, row, key, title, initial, callback=None):
        self.vars[key] = tk.BooleanVar(self.root, value=initial)
        ttk.Checkbutton(frame, text=title, variable=self.vars[key], style="Card.TCheckbutton",
                        command=callback).grid(row=row, columnspan=3, sticky="w", pady=7)

    def combo(self, frame, row, key, title, options, initial):
        self.vars[key] = tk.StringVar(self.root, value=initial)
        ttk.Label(frame, text=title, style="Card.TLabel").grid(row=row, column=0, sticky="w", padx=(0, 14))
        widget = ttk.Combobox(frame, state="readonly", values=options, textvariable=self.vars[key],
                              exportselection=False, width=34)
        widget.grid(row=row, column=1, sticky="ew", pady=5)
        return widget

    @staticmethod
    def hint(frame, row, text):
        widget = ttk.Label(frame, text=text, style="Hint.TLabel", wraplength=630, justify="left")
        widget.grid(row=row, columnspan=3, sticky="w", pady=(7, 1))
        return widget

    def service(self, i):
        frame = self.tab(STAGES[i])
        options = PRESETS[i]
        first = options[0]
        provider = self.combo(frame, 0, f"provider{i}", "平台预设", [o.name for o in options], first.name)
        self.providers.append(provider)
        self.entry(frame, 1, f"url{i}", "HTTPS 根地址", first.url)
        self.addresses.append(first.url)
        self.entry(frame, 2, f"model{i}", "模型 / 接入点 ID", first.model)
        self.entry(frame, 3, f"key{i}", "API Key", "", True)
        if i == 0:
            self.combo(frame, 4, "protocol", "接口协议", PROTOCOLS, PROTOCOLS[first.protocol])
            self.check(frame, 5, "vision", "模型支持图片（仅手动选择附图时发送照片）", first.vision)
            self.hint(frame, 6, "地址填到版本号或根目录。接口路径由程序补齐。豆包请填你开通的模型或接入点 ID。")
        elif i == 1:
            self.hint(frame, 4, "接收 WAV 的 /audio/transcriptions 接口。留空模型 ID 即可只用快捷提问。")
        else:
            self.entry(frame, 4, "voice", "音色 ID", first.voice)
            self.check(frame, 5, "tts", "启用语音播报", True)
            self.hint(frame, 6, "仅支持 /audio/speech 返回 24 kHz 单声道 16 位原始 PCM 的服务。")
        self.hints.append(self.hint(frame, 7, ""))
        provider.bind("<<ComboboxSelected>>", lambda event: self.choose(i))
        self.vars[f"url{i}"].trace_add("write", lambda *_: self.address_changed(i))

    def address_changed(self, i):
        url = self.vars[f"url{i}"].get()
        if url != self.addresses[i]:
            self.addresses[i] = url
            self.vars[f"key{i}"].set("")

    def choose(self, i):
        opt = PRESETS[i][self.providers[i].current()]
        self.vars[f"url{i}"].set(opt.url)
        self.vars[f"model{i}"].set(opt.model)
        if i == 0:
            self.vars["protocol"].set(PROTOCOLS[opt.protocol])
            self.vars["vision"].set(opt.vision)
        elif i == 2:
            self.vars["voice"].set(opt.voice)

    def toggle_open(self):
        opened = self.vars["opened"].get()
        if opened:
            self.vars["password"].set("")
        self.secrets[0][1].configure(state="disabled" if opened else "normal")

    def read(self):
        v = self.vars
        p = Preferences()
        for key in ("wifi", "ssid", "password", "opened", "cloud", "vision", "tts", "voice", "mirror", "context"):
            setattr(p, key, v[key].get())
        for key in ("volume", "gain", "light"):
            setattr(p, key, int(v[key].get()))
        p.protocol = PROTOCOLS.index(v["protocol"].get())
        p.services = [Endpoint(*(v[f"{k}{i}"].get() for k in ("url", "model", "key"))) for i in range(3)]
        return p

    def changed(self, *_):
        if self._initializing:
            return
        p = self.read()
        states = []
        for i, name in enumerate(STAGES):
            source = p.key_source(i)
            hint = "请填写密钥，切换根地址会清空当前密钥。" if source is None else (
                "已填写独立密钥。切换根地址会清空当前密钥。" if source == i else
                "根地址一致，留空将沿用" + STAGES[source] + "的密钥。")
            self.hints[i].configure(text=hint)
            state = ("已关闭" if i == 2 and (not p.tts or not p.volume) else
                     "已填" if p.ready(i) else "待填" if i == 0 else "未配置")
            states.append(f"{name}  {state}")
        self.summary.set(("云端模式" if p.cloud else "本地录放") + "   ·   " + "   ·   ".join(states))

    def prepare(self):
        try:
            config = self.read()
            return config, nvs_image(config)
        except ValueError as exc:
            messagebox.showerror("请检查设置", str(exc), parent=self.root)
        except Exception:
            messagebox.showerror("配置失败", "请核对 IDF 6.1 的 NVS 生成工具。", parent=self.root)
        return None

    def check_only(self):
        if self.prepare():
            messagebox.showinfo("格式检查通过", "配置格式和分区大小正确。未连接设备，也未向平台验证密钥。", parent=self.root)

    def submit(self):
        if self.writing:
            return
        port = self.port.get().strip()
        if not port:
            messagebox.showerror("请选择串口", "请先选中 P4 所在的串口。", parent=self.root)
            return
        result = self.prepare()
        if not result:
            return
        p, image = result
        summary = "云端对话已开启" if p.cloud else "仅本地录放"
        routes = [f"{name}  {p.services[i].url}" for i, name in enumerate(STAGES)
                  if p.ready(i) and (i != 2 or p.tts)]
        summary += "\n" + "\n".join(routes)
        if not messagebox.askokcancel("确认替换全部设置",
            f"将覆盖 {port} 上的 Wi-Fi、密钥、模型和设备偏好，然后重启 P4。\n"
            "未填写的旧设置也会清除。请核对下方服务地址。\n\n" + summary,
            icon="warning", default="cancel", parent=self.root):
            return
        self.writing = True
        self.write.configure(state="disabled", text="正在校验并写入…")
        self.validate.configure(state="disabled")
        self.write.grab_set()

        def worker():
            try:
                program(port, image)
                self.events.put(None)
            except ValueError as exc:
                self.events.put(str(exc))
            except BaseException as exc:
                self.events.put(f"操作失败（{type(exc).__name__}）。请关闭串口监视器，检查 P4 供电、串口及 IDF 6.1 环境。")
        threading.Thread(target=worker, daemon=False).start()
        self.root.after(100, self.poll)

    def poll(self):
        try:
            error = self.events.get_nowait()
        except queue.Empty:
            self.root.after(100, self.poll)
            return
        self.write.grab_release()
        self.writing = False
        self.write.configure(state="normal", text="写入并重启 P4")
        self.validate.configure(state="normal")
        if error:
            messagebox.showerror("未完成写入", error, parent=self.root)
            return
        self.clear_inputs()
        messagebox.showinfo("写入成功", "已校验设置分区并重启 P4。窗口中的密码和密钥已清空。", parent=self.root)
        self.close()

    def clear_inputs(self):
        for flag, widget in self.secrets:
            flag.set(False)
            widget.configure(show="*")
        for name in ("password", "key0", "key1", "key2"):
            self.vars[name].set("")

    def close(self):
        if not self.writing:
            self.clear_inputs()
            self.root.destroy()


def launch(port=None):
    root = tk.Tk()
    Window(root, port)
    root.mainloop()
