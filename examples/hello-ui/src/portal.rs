use std::{
    fs::File,
    io::{self, Read, Write},
    os::{
        fd::{AsRawFd, FromRawFd, OwnedFd},
        unix::net::UnixStream,
    },
    time::Duration,
};

pub fn save_file(contents: &[u8]) -> io::Result<Option<()>> {
    if contents.len() > 64 * 1024 * 1024 {
        return Err(io::Error::other("Save As accepts files up to 64 MiB"));
    }
    let path = std::env::var("FBA_SAVE_PORTAL_SOCKET")
        .ok()
        .filter(|s| !s.is_empty())
        .ok_or_else(|| {
            io::Error::new(
                io::ErrorKind::PermissionDenied,
                "File-save permission is off",
            )
        })?;
    let mut socket = UnixStream::connect(path)?;
    socket.set_read_timeout(Some(Duration::from_secs(310)))?;
    socket.set_write_timeout(Some(Duration::from_secs(300)))?;
    save_to(&mut socket, contents)
}

fn status(socket: &mut UnixStream) -> io::Result<Vec<u8>> {
    let mut line = Vec::new();
    while line.len() < 16 {
        let mut byte = [0];
        socket.read_exact(&mut byte)?;
        line.push(byte[0]);
        if byte[0] == b'\n' {
            return Ok(line);
        }
    }
    Err(io::Error::other("Invalid save-portal response"))
}

fn save_to(socket: &mut UnixStream, contents: &[u8]) -> io::Result<Option<()>> {
    socket.write_all(b"SAVE\n")?;
    match status(socket)?.as_slice() {
        b"CANCEL\n" => return Ok(None),
        b"READY\n" => (),
        _ => {
            return Err(io::Error::other(
                "Choose a new filename in a folder you own; existing files are never replaced",
            ))
        }
    }
    writeln!(socket, "{}", contents.len())?;
    socket.write_all(contents)?;
    socket.write_all(b"COMMIT\n")?;
    match status(socket)
        .map_err(|_| {
            io::Error::other("Save confirmation lost; check your chosen location before retrying")
        })?
        .as_slice()
    {
        b"SAVED\n" => Ok(Some(())),
        _ => Err(io::Error::other(
            "Save was not confirmed; check your chosen location before retrying",
        )),
    }
}

pub fn open_file() -> io::Result<Option<File>> {
    let path = std::env::var("FBA_PORTAL_SOCKET")
        .ok()
        .filter(|s| !s.is_empty())
        .ok_or_else(|| {
            io::Error::new(
                io::ErrorKind::PermissionDenied,
                "File-open permission is off",
            )
        })?;
    let mut socket = UnixStream::connect(path)?;
    socket.set_read_timeout(Some(Duration::from_secs(310)))?;
    socket.set_write_timeout(Some(Duration::from_secs(5)))?;
    socket.write_all(b"OPEN\n")?;
    receive_file(&socket)
}

fn receive_file(socket: &UnixStream) -> io::Result<Option<File>> {
    let mut payload = [0u8; 16];
    let mut control = [0usize; 16];
    let mut iov = libc::iovec {
        iov_base: payload.as_mut_ptr().cast(),
        iov_len: payload.len(),
    };
    let mut message: libc::msghdr = unsafe { std::mem::zeroed() };
    message.msg_iov = &mut iov;
    message.msg_iovlen = 1;
    message.msg_control = control.as_mut_ptr().cast();
    message.msg_controllen = std::mem::size_of_val(&control) as _;
    let count = unsafe { libc::recvmsg(socket.as_raw_fd(), &mut message, libc::MSG_CMSG_CLOEXEC) };
    if count < 0 {
        return Err(io::Error::last_os_error());
    }
    let mut descriptors = Vec::new();
    unsafe {
        let mut header = libc::CMSG_FIRSTHDR(&message);
        while !header.is_null() {
            if (*header).cmsg_level == libc::SOL_SOCKET && (*header).cmsg_type == libc::SCM_RIGHTS {
                let length = (*header).cmsg_len as usize;
                let base = libc::CMSG_LEN(0) as usize;
                if length >= base {
                    for index in 0..(length - base) / std::mem::size_of::<libc::c_int>() {
                        let fd = libc::CMSG_DATA(header)
                            .cast::<libc::c_int>()
                            .add(index)
                            .read_unaligned();
                        descriptors.push(OwnedFd::from_raw_fd(fd));
                    }
                }
            }
            header = libc::CMSG_NXTHDR(&message, header);
        }
    }
    let invalid = || io::Error::new(io::ErrorKind::InvalidData, "Invalid file-portal response");
    if message.msg_flags & (libc::MSG_CTRUNC | libc::MSG_TRUNC) != 0 {
        return Err(invalid());
    }
    let mut count = count as usize;
    let mut stream = socket;
    while !payload[..count].contains(&b'\n') {
        if count == payload.len() {
            return Err(invalid());
        }
        let read = stream.read(&mut payload[count..])?;
        if read == 0 {
            return Err(invalid());
        }
        count += read;
    }
    match &payload[..count] {
        b"CANCEL\n" if descriptors.is_empty() => Ok(None),
        b"OK\n" if descriptors.len() == 1 => {
            let fd = descriptors.pop().unwrap();
            let flags = unsafe { libc::fcntl(fd.as_raw_fd(), libc::F_GETFL) };
            let file = File::from(fd);
            if flags < 0 || flags & libc::O_ACCMODE != libc::O_RDONLY || !file.metadata()?.is_file()
            {
                return Err(invalid());
            }
            Ok(Some(file))
        }
        b"ERROR\n" if descriptors.is_empty() => {
            Err(io::Error::other("The selected file could not be shared"))
        }
        _ => Err(invalid()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;
    #[test]
    fn save_waits_for_consent_and_acknowledgement() {
        for reply in [
            b"CANCEL\n".as_slice(),
            b"ERROR\n",
            b"UNKNOWN\n",
            b"XXXXXXXXXXXXXXXX",
        ] {
            let (mut client, mut broker) = UnixStream::pair().unwrap();
            broker.write_all(reply).unwrap();
            let result = save_to(&mut client, b"synthetic export");
            if reply == b"CANCEL\n" {
                assert!(result.unwrap().is_none());
            } else {
                assert!(result.is_err());
            }
            drop(client);
            let mut request = String::new();
            broker.read_to_string(&mut request).unwrap();
            assert_eq!(request, "SAVE\n");
        }
        for reply in [b"SAVED\n".as_slice(), b"ERROR\n", b""] {
            let (mut client, mut broker) = UnixStream::pair().unwrap();
            let worker = std::thread::spawn(move || {
                broker.write_all(b"READY\n").unwrap();
                let mut request = [0; 31];
                broker.read_exact(&mut request).unwrap();
                assert_eq!(&request, b"SAVE\n16\nsynthetic exportCOMMIT\n");
                broker.write_all(reply).unwrap();
            });
            let result = save_to(&mut client, b"synthetic export");
            if reply == b"SAVED\n" {
                assert!(result.unwrap().is_some());
            } else {
                assert!(result.is_err());
            }
            worker.join().unwrap();
        }
    }
    #[test]
    fn malformed_and_cancelled_responses_do_not_grant_a_file() {
        for (message, valid_cancel) in [
            (b"CANCEL\n".as_slice(), true),
            (b"OK\n".as_slice(), false),
            (b"UNKNOWN\n".as_slice(), false),
        ] {
            let (mut sender, receiver) = UnixStream::pair().unwrap();
            sender.write_all(message).unwrap();
            let result = receive_file(&receiver);
            if valid_cancel {
                assert!(result.unwrap().is_none());
            } else {
                assert!(result.is_err());
            }
        }
    }
    fn send_descriptor(socket: &UnixStream, descriptor: &File, payload: &[u8]) {
        let mut control = [0usize; 8];
        let mut iov = libc::iovec {
            iov_base: payload.as_ptr() as *mut _,
            iov_len: payload.len(),
        };
        let mut message: libc::msghdr = unsafe { std::mem::zeroed() };
        message.msg_iov = &mut iov;
        message.msg_iovlen = 1;
        message.msg_control = control.as_mut_ptr().cast();
        message.msg_controllen =
            unsafe { libc::CMSG_SPACE(std::mem::size_of::<libc::c_int>() as _) } as _;
        unsafe {
            let header = libc::CMSG_FIRSTHDR(&message);
            (*header).cmsg_level = libc::SOL_SOCKET;
            (*header).cmsg_type = libc::SCM_RIGHTS;
            (*header).cmsg_len = libc::CMSG_LEN(std::mem::size_of::<libc::c_int>() as _) as _;
            libc::CMSG_DATA(header)
                .cast::<libc::c_int>()
                .write_unaligned(descriptor.as_raw_fd());
            assert_eq!(
                libc::sendmsg(socket.as_raw_fd(), &message, 0),
                payload.len() as isize
            );
        }
    }

    #[test]
    fn descriptors_must_be_read_only_regular_files_and_responses_can_be_partial() {
        let path = std::env::temp_dir().join(format!("fba-fd-test-{}", std::process::id()));
        std::fs::write(&path, b"synthetic consent document").unwrap();
        let read_only = File::open(&path).unwrap();
        let writable = std::fs::OpenOptions::new()
            .read(true)
            .write(true)
            .open(&path)
            .unwrap();
        let directory = File::open(path.parent().unwrap()).unwrap();
        for file in [&writable, &directory] {
            let (sender, receiver) = UnixStream::pair().unwrap();
            send_descriptor(&sender, file, b"OK\n");
            assert!(receive_file(&receiver).is_err());
        }
        let (mut sender, receiver) = UnixStream::pair().unwrap();
        let worker = std::thread::spawn(move || {
            send_descriptor(&sender, &read_only, b"O");
            std::thread::sleep(Duration::from_millis(20));
            sender.write_all(b"K\n").unwrap();
        });
        let mut selected = receive_file(&receiver).unwrap().unwrap();
        let mut text = String::new();
        selected.read_to_string(&mut text).unwrap();
        assert_eq!(text, "synthetic consent document");
        assert_ne!(
            unsafe { libc::fcntl(selected.as_raw_fd(), libc::F_GETFD) } & libc::FD_CLOEXEC,
            0
        );
        worker.join().unwrap();
        std::fs::remove_file(path).unwrap();
    }
}
