use zbus::blocking::{connection::Builder, Connection, Proxy};

fn denied<T: std::fmt::Debug>(result: zbus::Result<T>) {
    match result {
        Err(zbus::Error::MethodError(name, _, _)) => assert!(
            matches!(
                name.as_str(),
                "org.freedesktop.DBus.Error.AccessDenied"
                    | "org.freedesktop.DBus.Error.ServiceUnknown"
                    | "org.freedesktop.DBus.Error.NameHasNoOwner"
            ),
            "Unexpected error instead of policy denial: {name}"
        ),
        other => panic!("Expected policy denial, got {other:?}"),
    }
}

fn connect(path: &str) -> zbus::Result<Connection> {
    Builder::address(path)?.build()
}

fn main() -> zbus::Result<()> {
    assert_ne!(unsafe { libc::getuid() }, 0);
    let session = connect("unix:path=/.fba-session/bus")?;
    let bus = Proxy::new(
        &session,
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
    )?;
    let visible: bool = bus.call("NameHasOwner", &("org.freedesktop.secrets",))?;
    assert!(!visible, "Unapproved host service is visible");
    let secret = Proxy::new(
        &session,
        "org.freedesktop.secrets",
        "/org/fba/TestSecret",
        "org.fba.TestSecret",
    )?;
    denied(secret.call::<_, _, String>("Ping", &()));
    denied(bus.call::<_, _, u32>("RequestName", &("org.fba.UnapprovedName", 0u32)));
    let notifications = Proxy::new(
        &session,
        "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications",
    )?;
    let capabilities: Vec<String> = notifications.call("GetCapabilities", &())?;
    assert!(!capabilities.is_empty());
    let a11y = connect("unix:path=/.fba-session/a11y")?;
    let accessible = Proxy::new(
        &a11y,
        "org.a11y.atspi.Registry",
        "/org/a11y/atspi/accessible/root",
        "org.a11y.atspi.Accessible",
    )?;
    denied(
        accessible.call::<_, _, Vec<(String, zbus::zvariant::OwnedObjectPath)>>("GetChildren", &()),
    );
    let status = Proxy::new(
        &session,
        "org.a11y.Bus",
        "/org/a11y/bus",
        "org.freedesktop.DBus.Properties",
    )?;
    let enabled: zbus::zvariant::OwnedValue =
        status.call("Get", &("org.a11y.Status", "ScreenReaderEnabled"))?;
    assert!(bool::try_from(enabled).unwrap());
    denied(status.call::<_, _, ()>(
        "Set",
        &(
            "org.a11y.Status",
            "ScreenReaderEnabled",
            zbus::zvariant::Value::from(false),
        ),
    ));
    println!("notifications=allowed secrets=hidden name-owning=denied a11y-settings=read-only host-tree=denied");
    for name in ["selected.txt", "unselected.txt"] {
        assert!(std::fs::read(format!(
            "/home/fbatest/fba-hello-demo-20261230/desktop-artifacts/fixtures/{name}"
        ))
        .is_err());
    }
    let control = std::env::args()
        .nth(1)
        .expect("pass the actual host-only compositor control path");
    assert!(std::os::unix::net::UnixStream::connect(control).is_err());
    let runtime: Vec<_> = std::fs::read_dir("/.fba-session")
        .unwrap()
        .map(|entry| entry.unwrap())
        .collect();
    use std::os::unix::fs::FileTypeExt;
    for entry in runtime {
        if entry.file_type().unwrap().is_socket() {
            assert!(matches!(
                entry.file_name().to_str(),
                Some("wayland-1" | "bus" | "a11y" | "portal")
            ));
        }
    }
    assert!(std::fs::read_dir("/tmp/.X11-unix").is_err());

    println!("host-file=hidden X11=absent compositor-control=hidden");
    drop(a11y);
    drop(session);
    Ok(())
}
