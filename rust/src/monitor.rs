// monitor.rs - Treble-clean A52s power_supply uevent monitor loop.
//
// Does NOT fork+exec /system/bin/service (forbidden under Android 17 Treble
// SELinux Enforcing for vendor HAL domains); kernel power_supply uevents
// already drive android.hardware.health -> BatteryService updates natively.

use std::time::Duration;

use crate::charger::Charger;
use crate::constants::a52s;
use crate::nodes;
use crate::props;

const BYPASS_POLL_MS: i32 = 1000;
const IDLE_POLL_MS: i32 = 5000;
const UEVENT_BUFFER_SIZE: usize = 2048;
const POWER_SUPPLY_TAG: &[u8] = b"SUBSYSTEM=power_supply";

pub fn trigger_battery_update(_force: bool) {
    // Intentionally a no-op under SELinux Enforcing Treble: kernel power_supply
    // uevents already trigger health HAL / BatteryService updates.
}

fn is_power_online() -> bool {
    nodes::clamp0(nodes::read_int_path(a52s::AC_ONLINE)) > 0
        || nodes::clamp0(nodes::read_int_path(a52s::USB_ONLINE)) > 0
        || nodes::clamp0(nodes::read_int_path(a52s::WIRELESS_ONLINE)) > 0
}

pub fn run_monitor_loop(charger: &Charger) {
    let mut last_online: i32 = is_power_online() as i32;
    let mut last_status = nodes::read_string_path(a52s::BATTERY_STATUS);
    let mut last_watts: i32 = charger.fast_charge_watts_pub();
    let mut last_capacity: i32 = -1;
    let mut last_bypass_prop: i32 = props::is_bypass_prop_enabled() as i32;
    let mut last_bypass_node: i32 = -1;
    if last_bypass_prop == 1 {
        {
            let mut st = charger.lock_state();
            st.bypass.game_switch = 1;
        }
        let applied = charger.apply_bypass_policy(true);
        if applied >= 0 {
            last_bypass_node = applied;
        }
    }

    let mut uevent_fd = -1i32;
    unsafe {
        let fd = libc::socket(
            libc::AF_NETLINK,
            libc::SOCK_DGRAM | libc::SOCK_CLOEXEC | libc::SOCK_NONBLOCK,
            libc::NETLINK_KOBJECT_UEVENT,
        );
        if fd >= 0 {
            let mut sa: libc::sockaddr_nl = std::mem::zeroed();
            sa.nl_family = libc::AF_NETLINK as u16;
            sa.nl_groups = 1;
            if libc::bind(
                fd,
                &sa as *const libc::sockaddr_nl as *const libc::sockaddr,
                std::mem::size_of::<libc::sockaddr_nl>() as libc::socklen_t,
            ) < 0
            {
                libc::close(fd);
            } else {
                uevent_fd = fd;
            }
        }
    }

    while charger.running() {
        let poll_timeout_ms = if charger.has_active_bypass_policy() {
            BYPASS_POLL_MS
        } else {
            IDLE_POLL_MS
        };
        let mut got_power_supply_uevent = false;

        let wake_fd = charger.wake_fd();
        let mut pfds = [
            libc::pollfd {
                fd: -1,
                events: 0,
                revents: 0,
            },
            libc::pollfd {
                fd: -1,
                events: 0,
                revents: 0,
            },
        ];
        let mut nfds: usize = 0;
        let mut uevent_idx: Option<usize> = None;
        let mut wake_idx: Option<usize> = None;
        if uevent_fd >= 0 {
            uevent_idx = Some(nfds);
            pfds[nfds] = libc::pollfd {
                fd: uevent_fd,
                events: libc::POLLIN as i16,
                revents: 0,
            };
            nfds += 1;
        }
        if wake_fd >= 0 {
            wake_idx = Some(nfds);
            pfds[nfds] = libc::pollfd {
                fd: wake_fd,
                events: libc::POLLIN as i16,
                revents: 0,
            };
            nfds += 1;
        }

        if nfds > 0 {
            let ret = unsafe { libc::poll(pfds.as_mut_ptr(), nfds as u64, poll_timeout_ms) };
            if ret > 0 {
                if let Some(idx) = uevent_idx {
                    if (pfds[idx].revents & libc::POLLIN as i16) != 0 {
                        let mut buf = [0u8; UEVENT_BUFFER_SIZE];
                        loop {
                            let n = unsafe {
                                libc::recv(
                                    uevent_fd,
                                    buf.as_mut_ptr() as *mut libc::c_void,
                                    buf.len(),
                                    libc::MSG_DONTWAIT,
                                )
                            };
                            if n <= 0 {
                                break;
                            }
                            let slice = &buf[..n as usize];
                            if slice
                                .windows(POWER_SUPPLY_TAG.len())
                                .any(|w| w == POWER_SUPPLY_TAG)
                            {
                                got_power_supply_uevent = true;
                            }
                        }
                    }
                }
                if let Some(idx) = wake_idx {
                    if (pfds[idx].revents & libc::POLLIN as i16) != 0 {
                        let mut val: u64 = 0;
                        loop {
                            let n = unsafe {
                                libc::read(
                                    wake_fd,
                                    (&mut val as *mut u64) as *mut libc::c_void,
                                    std::mem::size_of::<u64>(),
                                )
                            };
                            if n <= 0 {
                                break;
                            }
                        }
                    }
                }
            }
        } else {
            std::thread::sleep(Duration::from_millis(poll_timeout_ms as u64));
        }

        if !charger.running() {
            break;
        }

        let bypass_prop = props::is_bypass_prop_enabled() as i32;
        if bypass_prop != last_bypass_prop {
            last_bypass_prop = bypass_prop;
            {
                let mut st = charger.lock_state();
                // Only drive game_switch from the vendor prop; never clobber
                // Battery Settings' independent up_limit_enabled state.
                st.bypass.game_switch = bypass_prop;
            }
            let applied = charger.apply_bypass_policy(true);
            if applied >= 0 {
                last_bypass_node = applied;
            }
        }

        if charger.has_active_bypass_policy() {
            let capacity = nodes::read_int_path(&Charger::capacity_node_path());
            let live_node = nodes::read_int_path(&Charger::bypass_node_path());
            let cap_changed = !nodes::is_error(capacity) && capacity != last_capacity;
            let node_diverged = !nodes::is_error(live_node) && live_node != last_bypass_node;
            if cap_changed || node_diverged {
                if !nodes::is_error(capacity) {
                    last_capacity = capacity;
                }
                let applied = charger.apply_bypass_policy(false);
                if applied >= 0 {
                    last_bypass_node = applied;
                }
            }
        } else {
            last_capacity = -1;
            last_bypass_node = -1;
        }

        let online = is_power_online() as i32;
        let status = nodes::read_string_path(a52s::BATTERY_STATUS);
        if got_power_supply_uevent || online != last_online || status != last_status {
            charger.fast_charge_refresh_pub();
            let watts = charger.fast_charge_watts_pub();
            if watts != last_watts || online != last_online || status != last_status {
                crate::log::info(&format!(
                    "Power change detected: watts={last_watts}->{watts} online={last_online}->{online} status={last_status}->{status}"
                ));
                last_watts = watts;
                last_online = online;
                last_status = status;
            }
        }
    }

    if uevent_fd >= 0 {
        unsafe { libc::close(uevent_fd) };
    }
}

pub mod libc {
    #![allow(non_camel_case_types)]

    pub type c_int = i32;
    pub type c_void = core::ffi::c_void;
    pub type socklen_t = u32;

    pub const AF_NETLINK: c_int = 16;
    pub const SOCK_DGRAM: c_int = 2;
    pub const SOCK_CLOEXEC: c_int = 0o2000000;
    pub const SOCK_NONBLOCK: c_int = 0o4000;
    pub const NETLINK_KOBJECT_UEVENT: c_int = 15;
    pub const POLLIN: c_int = 1;
    pub const MSG_DONTWAIT: c_int = 0x40;
    pub const EFD_CLOEXEC: c_int = 0o2000000;
    pub const EFD_NONBLOCK: c_int = 0o4000;

    #[repr(C)]
    pub struct sockaddr_nl {
        pub nl_family: u16,
        pub nl_pad: u16,
        pub nl_pid: u32,
        pub nl_groups: u32,
    }

    #[repr(C)]
    pub struct sockaddr {
        pub sa_family: u16,
        pub sa_data: [u8; 14],
    }

    #[repr(C)]
    pub struct pollfd {
        pub fd: c_int,
        pub events: i16,
        pub revents: i16,
    }

    unsafe extern "C" {
        pub fn socket(domain: c_int, ty: c_int, protocol: c_int) -> c_int;
        pub fn close(fd: c_int) -> c_int;
        pub fn bind(fd: c_int, addr: *const sockaddr, len: socklen_t) -> c_int;
        pub fn poll(fds: *mut pollfd, nfds: u64, timeout: c_int) -> c_int;
        pub fn recv(fd: c_int, buf: *mut c_void, len: usize, flags: c_int) -> isize;
        pub fn eventfd(initval: u32, flags: c_int) -> c_int;
        pub fn read(fd: c_int, buf: *mut c_void, count: usize) -> isize;
        pub fn write(fd: c_int, buf: *const c_void, count: usize) -> isize;
    }
}
