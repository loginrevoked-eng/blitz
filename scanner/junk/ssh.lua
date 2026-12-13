local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 22 or port == 2222
end

local function action(target)
    log_debug("SSH probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("SSH connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "SSH connect failed: " .. tostring(err)
    end

    local banner, read_err, read_code, partial = sock:read()
    sock:close()
    if not banner and read_code == "TIMEOUT" then banner = partial end
    if not banner then
        log_debug("SSH banner from %s:%d failed: %s", target.ip, target.port, tostring(read_err))
        return "SSH banner read failed: " .. tostring(read_err)
    end

    local line = banner:match("([^\r\n]+)")
    if not line then
        log_debug("SSH %s:%d sent an empty banner", target.ip, target.port)
        return "SSH sent an empty banner"
    end

    log_info("SSH %s:%d banner: %s", target.ip, target.port, line)
    return "SSH banner: " .. line
end

return {portrule = portrule, action = action}
