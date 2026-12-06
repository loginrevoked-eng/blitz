local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

-- ADB wire protocol constants
local A_CNXN = 0x4e584e43 -- "CNXN"
local A_OPEN = 0x4e45504f -- "OPEN"
local A_OKAY = 0x59414b4f -- "OKAY"
local A_CLSE = 0x45534c43 -- "CLSE"
local A_WRTE = 0x45545257 -- "WRTE"
local A_VERSION = 0x01000000
local A_MAXDATA = 0x00100000

local function portrule(port)
    return port == 5555
end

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
    if not b4 then return nil end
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
    local magic = (4294967295 - cmd) % 4294967296
    return u32le(cmd) .. u32le(arg0) .. u32le(arg1)
        .. u32le(#payload) .. u32le(checksum(payload)) .. u32le(magic) .. payload
end

local function read_exact(sock, n, cap)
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
        if cap and #buf > cap then
            return nil, "response too large"
        end
    end
    return buf
end

-- reads one full ADB message (header + payload)
local function read_message(sock)
    local header, err = read_exact(sock, 24, 1 << 20)
    if not header then return nil, nil, nil, nil, err end
    local cmd = read_u32le(header, 1)
    local arg0 = read_u32le(header, 5)
    local arg1 = read_u32le(header, 9)
    local data_len = read_u32le(header, 13) or 0
    local body = ""
    if data_len > 0 then
        local b, b_err = read_exact(sock, data_len, 1 << 20)
        if not b then return cmd, arg0, arg1, "", b_err end
        body = b
    end
    return cmd, arg0, arg1, body
end

local function action(target)
    log_debug("ADB probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("ADB connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "ADB connect failed: " .. tostring(err)
    end

    -- 1. CNXN handshake
    local cnxn = build_message(A_CNXN, A_VERSION, A_MAXDATA, "host::features=cmd,shell_v2\0")
    local sent, werr = sock:write(cnxn)
    if not sent then
        sock:close()
        return "ADB CNXN send failed: " .. tostring(werr)
    end

    local cmd, arg0, _, body, rerr = read_message(sock)
    if not cmd then
        sock:close()
        return "ADB CNXN read failed: " .. tostring(rerr)
    end
    if cmd ~= A_CNXN then
        sock:close()
        return string.format("ADB handshake failed, got cmd 0x%08x (expected CNXN)", cmd)
    end
    log_debug("ADB %s:%d CNXN ok, version=0x%08x", target.ip, target.port, arg0 or 0)

    -- 2. OPEN a shell stream, tagging each command's output so parsing doesn't
    -- rely on positional/shape guessing
    local local_id = 1
    local command = "shell:echo MODEL:$(getprop ro.product.model); "
        .. "echo MEM:$(grep MemTotal /proc/meminfo); "
        .. "echo UNAME:$(uname -a)\0"
    local open_msg = build_message(A_OPEN, local_id, 0, command)
    sent, werr = sock:write(open_msg)
    if not sent then
        sock:close()
        return "ADB OPEN send failed: " .. tostring(werr)
    end

    local remote_id
    cmd, arg0, _, body, rerr = read_message(sock)
    if not cmd then
        sock:close()
        return "ADB OPEN response read failed: " .. tostring(rerr)
    end
    if cmd == A_CLSE then
        sock:close()
        return "ADB shell stream rejected (device may require interactive auth)"
    end
    if cmd ~= A_OKAY then
        sock:close()
        return string.format("ADB unexpected reply to OPEN: 0x%08x", cmd)
    end
    remote_id = arg0

    -- 3. read WRTE packets until the peer closes the stream
    local output = ""
    while #output < 65536 do
        cmd, arg0, _, body, rerr = read_message(sock)
        if not cmd then
            break
        end
        if cmd == A_WRTE then
            output = output .. body
            sock:write(build_message(A_OKAY, local_id, remote_id, "")) -- must ack or stream stalls
        elseif cmd == A_CLSE then
            break
        end
    end
    sock:close()

    -- 4. parse by tag, not by position
    local model = output:match("MODEL:([^\r\n]*)")
    local mem_kb = output:match("MEM:.-MemTotal:%s*(%d+)%s*kB")
    local uname = output:match("UNAME:([^\r\n]*)")

    local parts = {}
    if model and #model > 0 then
        parts[#parts + 1] = "model=" .. model
    end
    if mem_kb then
        local mem_gb = string.format("%.1fGB", tonumber(mem_kb) / 1048576)
        parts[#parts + 1] = "ram=" .. mem_gb .. " (" .. mem_kb .. "kB)"
    end
    if uname and #uname > 0 then
        parts[#parts + 1] = "uname=" .. uname
    end

    if #parts == 0 then
        log_debug("ADB %s:%d shell returned no parsable output: %s", target.ip, target.port, output)
        return "ADB shell ok but output unparsed: " .. output:gsub("[\r\n]+", " | ")
    end

    local result = table.concat(parts, ", ")
    log_info("ADB %s:%d %s", target.ip, target.port, result)
    return result
end

return {portrule = portrule, action = action}