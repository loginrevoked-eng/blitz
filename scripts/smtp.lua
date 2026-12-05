local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 25 or port == 587
end

local function action(target)
    log_debug("SMTP probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("SMTP connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "SMTP connect failed: " .. tostring(err)
    end

    local greeting, read_err, read_code, partial = sock:read()
    sock:close()
    if not greeting and read_code == "TIMEOUT" then greeting = partial end
    if not greeting then
        log_debug("SMTP greeting from %s:%d failed: %s", target.ip, target.port, tostring(read_err))
        return "SMTP greeting read failed: " .. tostring(read_err)
    end

    local line = greeting:match("([^\r\n]+)")
    if not line then
        log_debug("SMTP %s:%d sent an empty greeting", target.ip, target.port)
        return "SMTP sent an empty greeting"
    end

    log_info("SMTP %s:%d greeting: %s", target.ip, target.port, line)
    return "SMTP greeting: " .. line
end

return {portrule = portrule, action = action}
