use eframe::egui::{self, Color32, RichText};
use std::{fs, io, path::PathBuf};

unsafe extern "C" {
    fn getuid() -> u32;
}

struct Hello {
    count: u64,
    path: PathBuf,
    status: String,
    about: bool,
    uid: u32,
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
        style.spacing.item_spacing = egui::vec2(12.0, 14.0);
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
            ui.add_space(36.0);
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
                        ui.label("2. Package its executable, libraries, and licenses as an .fba.");
                        ui.label("3. Install the bundle and launch it in a FreeBSD jail.");
                        ui.label("4. Keep your app data when the image changes.");
                    } else {
                        ui.label("A native Rust UI, launched from an FBA bundle.");
                        ui.add_space(20.0);
                        let greet = ui.add_sized(
                            [190.0, 48.0],
                            egui::Button::new(RichText::new("Say hello").color(Color32::WHITE))
                                .fill(Color32::from_rgb(39, 100, 194)),
                        );
                        if greet.clicked() {
                            greet.request_focus();
                            self.greet();
                        }
                        ui.label(&self.status);
                        ui.label(format!("Saved greetings: {}", self.count));
                    }
                    ui.add_space(28.0);
                    ui.separator();
                    ui.label(format!(
                        "{}  /  UID {}  /  Network off",
                        std::env::consts::OS,
                        self.uid
                    ));
                    ui.label("org.r-freebsd.HelloUI");
                    ui.label("Close and reopen this app: the greeting count stays.");
                    if ui.button("Close app").clicked() {
                        ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
                    }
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
