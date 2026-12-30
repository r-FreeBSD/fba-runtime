mod portal;

use eframe::egui::{self, Color32, RichText};
use eframe::glow::HasContext;
use std::{
    fs, io,
    io::{Read, Write},
    path::PathBuf,
    process::Command,
    sync::mpsc,
};

unsafe extern "C" {
    fn getuid() -> u32;
}

struct Hello {
    count: u64,
    path: PathBuf,
    status: String,
    about: bool,
    uid: u32,
    internet: bool,
    network_status: String,
    request: Option<mpsc::Receiver<String>>,
    renderer: String,
    gpu: String,
    desktop_status: String,
    desktop_request: Option<mpsc::Receiver<String>>,
    zoom: f32,
}

fn read_count(path: &std::path::Path) -> io::Result<u64> {
    match fs::read_to_string(path) {
        Ok(text) => text.trim().parse().map_err(|_| {
            io::Error::new(io::ErrorKind::InvalidData, "Invalid saved greeting count")
        }),
        Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(0),
        Err(error) => Err(error),
    }
}

fn save_count(path: &std::path::Path, count: u64) -> io::Result<()> {
    let temporary = path.with_extension("new");
    fs::write(&temporary, format!("{count}\n"))?;
    fs::rename(temporary, path)
}

fn check_https() -> String {
    match Command::new("/usr/bin/fetch")
        .args([
            "-4",
            "-q",
            "-T",
            "10",
            "-o",
            "/dev/null",
            "https://example.com/",
        ])
        .env("SSL_CERT_FILE", "/etc/ssl/cert.pem")
        .output()
    {
        Ok(result) if result.status.success() => "HTTPS succeeded; certificate verified.".into(),
        Ok(result) => format!(
            "HTTPS failed: {}",
            String::from_utf8_lossy(&result.stderr)
                .chars()
                .take(240)
                .collect::<String>()
                .trim()
        ),
        Err(error) => format!("Could not start HTTPS check: {error}"),
    }
}

fn status_label(ui: &mut egui::Ui, text: &str) {
    let response = ui.label(text);
    ui.ctx().accesskit_node_builder(response.id, |node| {
        node.set_live(egui::accesskit::Live::Polite)
    });
}

fn audio_test() -> io::Result<()> {
    use std::os::unix::fs::OpenOptionsExt;
    if !matches!(
        std::env::var("FBA_AUDIO").as_deref(),
        Ok("playback" | "duplex")
    ) {
        return Err(io::Error::new(
            io::ErrorKind::PermissionDenied,
            "Playback permission is off or unavailable",
        ));
    }
    let path =
        std::env::var("FBA_AUDIO_DEVICE").map_err(|_| io::Error::other("No playback device"))?;
    fs::OpenOptions::new()
        .write(true)
        .custom_flags(libc::O_NONBLOCK | libc::O_NOFOLLOW)
        .open(path)?
        .write_all(&[0x80; 1600])
}

impl Hello {
    fn new(cc: &eframe::CreationContext<'_>) -> io::Result<Self> {
        cc.egui_ctx.set_visuals(egui::Visuals::dark());
        let mut style = (*cc.egui_ctx.global_style()).clone();
        style
            .text_styles
            .insert(egui::TextStyle::Body, egui::FontId::proportional(16.0));
        style
            .text_styles
            .insert(egui::TextStyle::Button, egui::FontId::proportional(16.0));
        style.spacing.item_spacing = egui::vec2(12.0, 8.0);
        style.spacing.button_padding = egui::vec2(18.0, 12.0);
        style.visuals.panel_fill = Color32::from_rgb(19, 26, 38);
        style.visuals.selection.bg_fill = Color32::from_rgb(39, 100, 194);
        cc.egui_ctx.set_global_style(style);
        let path = PathBuf::from(
            std::env::var_os("HOME")
                .ok_or_else(|| io::Error::new(io::ErrorKind::NotFound, "HOME is required"))?,
        )
        .join("greeting-count");
        Ok(Self {
            count: read_count(&path)?,
            path,
            status: "Ready to say hello.".into(),
            about: false,
            uid: unsafe { getuid() },
            internet: std::env::var("FBA_NETWORK").as_deref() == Ok("internet"),
            network_status: "No request sent. Check connects only to example.com.".into(),
            request: None,
            renderer: cc
                .gl
                .as_ref()
                .map(|gl| unsafe { gl.get_parameter_string(eframe::glow::RENDERER) })
                .unwrap_or_else(|| "Unavailable".into()),
            gpu: match std::env::var("FBA_GPU").as_deref() {
                Ok("render-nodes") => "Render-device access granted",
                Ok("unavailable") => {
                    "GPU requested; no accessible render device (software fallback)"
                }
                _ => "GPU access off",
            }
            .into(),
            desktop_status: "File sharing requires your selection in a host dialog.".into(),
            desktop_request: None,
            zoom: 100.0,
        })
    }

    fn greet(&mut self) {
        let Some(next) = self.count.checked_add(1) else {
            self.status = "The greeting counter is full.".into();
            return;
        };
        match save_count(&self.path, next) {
            Ok(()) => {
                self.count = next;
                self.status = "Hello, world! Your greeting is saved.".into();
            }
            Err(error) => self.status = format!("Could not save your greeting: {error}"),
        }
    }
}

impl eframe::App for Hello {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        ui.ctx()
            .accesskit_node_builder(egui::accesskit_root_id(), |node| {
                node.set_label("Hello World — FBA")
            });
        if let Some(receiver) = &self.request {
            if let Ok(status) = receiver.try_recv() {
                self.network_status = status;
                self.request = None;
            }
        }
        if let Some(receiver) = &self.desktop_request {
            if let Ok(status) = receiver.try_recv() {
                self.desktop_status = status;
                self.desktop_request = None;
            }
        }
        egui::Panel::left("navigation")
            .exact_size(180.0)
            .show_inside(ui, |ui| {
                ui.add_space(24.0);
                ui.heading(RichText::new("FBA").color(Color32::from_rgb(112, 173, 255)));
                ui.label("FreeBSD Apps");
                ui.add_space(28.0);
                if ui.selectable_label(!self.about, "Hello World").clicked() {
                    self.about = false;
                }
                if ui.selectable_label(self.about, "How it works").clicked() {
                    self.about = true;
                }
            });
        egui::CentralPanel::default().show_inside(ui, |ui| {
            egui::ScrollArea::vertical().show(ui, |ui| {
                ui.add_space(20.0);
                ui.horizontal(|ui| {
                    ui.add_space(24.0);
                    ui.vertical(|ui| {
                        ui.label(
                            RichText::new("YOUR FIRST BSD APP BUNDLE")
                                .color(Color32::from_rgb(112, 173, 255)),
                        );
                        ui.add_space(8.0);
                        ui.heading(
                            RichText::new(if self.about {
                                "Source to window."
                            } else {
                                "Hello, BSD."
                            })
                            .size(36.0),
                        );
                        ui.add_space(16.0);
                        if self.about {
                            ui.label("1. Compile the Rust application.");
                            ui.label(
                                "2. Package its executable, libraries, and licenses as an .fba.",
                            );
                            ui.label("3. Install the bundle and launch it in a FreeBSD jail.");
                            ui.label("4. Keep your app data when the image changes.");
                        } else {
                            ui.label("A native Rust UI, launched from an FBA bundle.");
                            ui.add_space(8.0);
                            let greet = ui.add_sized(
                                [190.0, 48.0],
                                egui::Button::new(RichText::new("Say hello").color(Color32::WHITE))
                                    .fill(Color32::from_rgb(39, 100, 194)),
                            );
                            if greet.clicked() {
                                greet.request_focus();
                                self.greet();
                            }
                            status_label(ui, &self.status);
                            ui.label(format!("Saved greetings: {}", self.count));
                        }
                        ui.add_space(12.0);
                        ui.separator();
                        ui.horizontal_wrapped(|ui| {
                            if ui
                                .add_enabled(
                                    self.request.is_none(),
                                    egui::Button::new("Check internet"),
                                )
                                .clicked()
                            {
                                if self.internet {
                                    let (send, receive) = mpsc::channel();
                                    self.request = Some(receive);
                                    self.network_status =
                                        "Connecting securely to example.com…".into();
                                    let context = ui.ctx().clone();
                                    std::thread::spawn(move || {
                                        let _ = send.send(check_https());
                                        context.request_repaint();
                                    });
                                } else {
                                    self.network_status =
                                        "Internet access denied by this app's permissions.".into();
                                }
                            }
                            ui.label(if self.internet {
                                "Internet permitted"
                            } else {
                                "Internet off"
                            });
                        });
                        status_label(ui, &self.network_status);
                        ui.horizontal_wrapped(|ui| {
                            if ui.add_enabled(self.desktop_request.is_none(), egui::Button::new("Open a document")).clicked() {
                                let (send, receive) = mpsc::channel();
                                self.desktop_request = Some(receive);
                                self.desktop_status = "Waiting for your file selection…".into();
                                let context = ui.ctx().clone();
                                std::thread::spawn(move || {
                                    let message = match portal::open_file() {
                                        Ok(Some(file)) => {
                                            let mut bytes = Vec::new();
                                            match file.take(4096).read_to_end(&mut bytes) {
                                                Ok(_) => format!("Read-only document: {}", String::from_utf8_lossy(&bytes).chars().take(100).collect::<String>()),
                                                Err(error) => format!("Could not read document: {error}"),
                                            }
                                        }
                                        Ok(None) => "File sharing cancelled. No file was granted.".into(),
                                        Err(error) => format!("File sharing failed: {error}"),
                                    };
                                    let _ = send.send(message);
                                    context.request_repaint();
                                });
                            }
                            if ui.add_enabled(self.desktop_request.is_none(), egui::Button::new("Save greeting as…")).clicked() {
                                let (send, receive) = mpsc::channel();
                                self.desktop_request = Some(receive);
                                self.desktop_status = "Choose a new filename in the host Save As dialog…".into();
                                let contents = format!("Hello from an FBA!\nSaved greetings: {}\n", self.count);
                                let context = ui.ctx().clone();
                                std::thread::spawn(move || {
                                    let message = match portal::save_file(contents.as_bytes()) {
                                        Ok(Some(())) => "Greeting saved to your chosen location. No folder access was granted.".into(),
                                        Ok(None) => "Save cancelled. No file was created.".into(),
                                        Err(error) => format!("Save As: {error}"),
                                    };
                                    let _ = send.send(message);
                                    context.request_repaint();
                                });
                            }
                            if ui.add_enabled(self.desktop_request.is_none(), egui::Button::new("Test audio output")).clicked() {
                                let (send, receive) = mpsc::channel();
                                self.desktop_request = Some(receive);
                                self.desktop_status = "Checking audio output…".into();
                                let context = ui.ctx().clone();
                                std::thread::spawn(move || {
                                    let message = match audio_test() {
                                        Ok(()) => "Audio output accepted a short silent test. Microphone access stays off.".into(),
                                        Err(error) => format!("Audio output: {error}"),
                                    };
                                    let _ = send.send(message);
                                    context.request_repaint();
                                });
                            }
                        });
                        status_label(ui, &self.desktop_status);
                        ui.label(format!("Display: {}", if std::env::var_os("WAYLAND_DISPLAY").is_some() { "isolated Wayland" } else { "legacy X11" }));
                        ui.label(format!("Audio: {} / Camera: {}", std::env::var("FBA_AUDIO").unwrap_or_default(), std::env::var("FBA_CAMERA").unwrap_or_default()));
                        ui.horizontal(|ui| {
                            if ui.add(egui::Slider::new(&mut self.zoom, 100.0..=200.0).text("Text scale").show_value(false)).changed() {
                                ui.ctx().set_zoom_factor(self.zoom / 100.0);
                            }
                            ui.label(format!("{:.0}%", self.zoom));
                        });
                        ui.label(&self.gpu);
                        ui.label(format!("Renderer: {}", self.renderer));
                        ui.label(format!("{}  /  UID {}", std::env::consts::OS, self.uid));
                        ui.label("org.r-freebsd.HelloUI");
                        ui.label("Close and reopen this app: the greeting count stays.");
                        if ui.button("Close app").clicked() {
                            ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
                        }
                    });
                });
            });
        });
    }
}

fn main() -> eframe::Result {
    eframe::run_native(
        "Hello World — FBA",
        eframe::NativeOptions {
            viewport: egui::ViewportBuilder::default()
                .with_inner_size([960.0, 640.0])
                .with_min_inner_size([820.0, 520.0]),
            renderer: eframe::Renderer::Glow,
            ..Default::default()
        },
        Box::new(|cc| Ok(Box::new(Hello::new(cc)?))),
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn greetings_survive_a_new_app_instance() {
        let dir = std::env::temp_dir().join(format!("fba-hello-test-{}", std::process::id()));
        fs::create_dir(&dir).unwrap();
        let path = dir.join("count");
        assert_eq!(read_count(&path).unwrap(), 0);
        save_count(&path, 3).unwrap();
        assert_eq!(read_count(&path).unwrap(), 3);
        fs::write(&path, "broken").unwrap();
        assert!(read_count(&path).is_err());
        fs::remove_dir_all(dir).unwrap();
    }
}
