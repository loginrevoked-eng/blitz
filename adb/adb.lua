local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

-- ADB wire protocol constants
local A_CNXN = 0x4e584e43 -- "CNXN" as little-endian u32
local A_VERSION = 0x01000000
local A_MAXDATA = 0x00100000 -- 1MB, matches modern adb clients

local function portrule(port)
    return port == 5555
end

-- little-endian u32 pack/unpack without relying on string.pack (bit manipulation,
-- in case this scripting env's Lua build lacks string.pack/unpack)
local function u32le(n)
    return string.char(
        n % 256,
        math.floor(n / 256) % 256,
        math.floor(n / 65536) % 256,
        math.floor(n / 16777216) % 256
    )
end

local function read_u32le(s, pos)
    local b1, b2, b3, b4 = s:byte(pos, pos + 3)
    if not b4 then
        return nil
    end
    return b1 + b2 * 256 + b3 * 65536 + b4 * 16777216
end

local function checksum(payload)
    local sum = 0
    for i = 1, #payload do
        sum = (sum + payload:byte(i)) % 4294967296
    end
    return sum
end

local function build_message(cmd, arg0, arg1, payload)
    payload = payload or ""
    local magic = (4294967295 - cmd) % 4294967296 -- cmd XOR 0xFFFFFFFF, cmd has no shared high bits so sub works
    local header = u32le(cmd) .. u32le(arg0) .. u32le(arg1)
        .. u32le(#payload) .. u32le(checksum(payload)) .. u32le(magic)
    return header .. payload
end

-- read exactly n bytes, respecting the scanner's TIMEOUT/partial-read convention
local function read_exact(sock, n, deadline_bytes)
    local buf = ""
    while #buf < n do
        local chunk, err, code, partial = sock:read()
        if chunk then
            buf = buf .. chunk
        else
            if code == "TIMEOUT" and partial then
                buf = buf .. partial
            end
            if #buf < n then
                return nil, err or "short read"
            end
        end
        if deadline_bytes and #buf > deadline_bytes then
            return nil, "response too large"
        end
    end
    return buf
end

local function action(target)
    log_debug("ADB probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("ADB connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "ADB connect failed: " .. tostring(err)
    end

    local payload = "host::features=cmd,shell_v2\0"
    local msg = build_message(A_CNXN, A_VERSION, A_MAXDATA, payload)

    local sent, write_err = sock:write(msg)
    if not sent then
        sock:close()
        log_debug("ADB CNXN send to %s:%d failed: %s", target.ip, target.port, tostring(write_err))
        return "ADB CNXN send failed: " .. tostring(write_err)
    end

    -- header is fixed 24 bytes
    local header, hdr_err = read_exact(sock, 24, 1 << 20)
    if not header then
        sock:close()
        log_debug("ADB header read from %s:%d failed: %s", target.ip, target.port, tostring(hdr_err))
        return "ADB response read failed: " .. tostring(hdr_err)
    end

    local cmd = read_u32le(header, 1)
    local arg0 = read_u32le(header, 5)
    local data_len = read_u32le(header, 13)

    local body = ""
    if data_len and data_len > 0 then
        local b, b_err = read_exact(sock, data_len, 1 << 20)
        if b then
            body = b
        else
            log_debug("ADB body read from %s:%d incomplete: %s", target.ip, target.port, tostring(b_err))
        end
    end
    sock:close()

    if cmd == A_CNXN then
        local banner = body:gsub("\0", "")
        local device_id = banner:match("^device::([^\0]*)") or banner:match("^device::(.*)")
        log_info("ADB %s:%d CNXN version=0x%08x banner=%s", target.ip, target.port, arg0 or 0, banner)
        if device_id and #device_id > 0 then
            return "ADB device: " .. device_id
        end
        return "ADB CNXN received, banner: " .. banner
    end

    log_debug("ADB %s:%d replied with non-CNXN command 0x%08x", target.ip, target.port, cmd or 0)
    return string.format("ADB replied with command 0x%08x (unexpected)", cmd or 0)
end

return {portrule = portrule, action = action}