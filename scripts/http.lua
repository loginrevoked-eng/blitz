local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 80 or port == 8000 or port == 8080 or port == 8888
end

local function action(target)
    log_debug("HTTP probe starting for %s:%d", target.ip, target.port)
    local sock, err = tcp.connect(target.ip, target.port)
    if not sock then
        log_debug("HTTP connect to %s:%d failed: %s", target.ip, target.port, tostring(err))
        return "HTTP connect failed: " .. tostring(err)
    end

    local host = target.ip
    if target.port ~= 80 then
        host = host .. ":" .. tostring(target.port)
    end

    local sent, write_err = sock:write("GET / HTTP/1.1\r\nHost: " .. host .. "\r\nConnection: close\r\n\r\n")
    if not sent then
        sock:close()
        log_debug("HTTP request to %s:%d failed: %s", target.ip, target.port, tostring(write_err))
        return "HTTP request failed: " .. tostring(write_err)
    end

    local response = ""
    while #response < 65536 and not response:find("\r\n\r\n", 1, true) do
        local chunk, read_err, read_code, partial = sock:read()
        if chunk then
            response = response .. chunk
        else
            if read_code == "TIMEOUT" and partial then
                response = response .. partial
            elseif #response == 0 then
                sock:close()
                log_debug("HTTP response from %s:%d failed: %s", target.ip, target.port, tostring(read_err))
                return "HTTP response read failed: " .. tostring(read_err)
            end
            break
        end
    end
    sock:close()

    local server = response:match("[\r\n][Ss][Ee][Rr][Vv][Ee][Rr]:[ \t]*([^\r\n]*)")
    if server then
        log_info("HTTP %s:%d Server: %s", target.ip, target.port, server)
        return "Server: " .. server
    end

    local status = response:match("^(HTTP/%d%.%d+ [^\r\n]+)")
    if status then
        log_debug("HTTP %s:%d %s (Server header absent)", target.ip, target.port, status)
        return status .. " (Server header absent)"
    end
    log_debug("HTTP %s:%d returned no recognizable Server header or status", target.ip, target.port)
    return "No HTTP Server header received"
end

return {portrule = portrule, action = action}
