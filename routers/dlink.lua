local log_debug = logger.core_logger_debug
local log_info = logger.core_logger_info

local function portrule(port)
    return port == 80 or port == 8000 or port == 8080 or port == 8888
end

local MODEL_PATTERNS = {
    "dsl%-526b", "dsl%-2640b", "dsl%-2640t", "dsl%-2740", "dsl%-2740r", "dsl%-2780b",
    "dsl%-500", "dsl%-500g", "dsl%-502g",
    "dir%-600", "dir%-608", "dir%-610", "dir%-611", "dir%-615", "dir%-905", "dir%-905l",
    "dns%-320", "dns%-325", "dns%-345", "sharecenter"
}

local function matches_dlink(text)
    local lower = text:lower()
    if lower:find("d%-link") or lower:find("dlink") then
        return true
    end
    for _, model in ipairs(MODEL_PATTERNS) do
        if lower:find(model) then
            return true
        end
    end
    return false
end

-- Only check header fields that actually carry vendor/branding info, not the
-- whole raw header blob (avoids matching inside cookies, dates, etc.)
local function has_dlink_header(headers)
    for line in headers:gmatch("[^\r\n]+") do
        local lname = line:lower()
        if lname:find("^server:") or lname:find("^www%-authenticate:")
            or lname:find("^x%-powered%-by:") or lname:find("^location:") then
            if matches_dlink(line) then
                return true
            end
        end
    end
    return false
end

-- Body often carries the brand (login page title, etc.) when headers don't.
-- Only look at a reasonable prefix so we don't scan megabytes of HTML.
local function has_dlink_body(body)
    return matches_dlink(body:sub(1, 8192))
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

    -- Keep reading until the server closes the connection (we asked for
    -- Connection: close) or we hit the cap — we want body, not just headers.
    local response = ""
    while #response < 65536 do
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

    local header_end = response:find("\r\n\r\n", 1, true)
    local headers = header_end and response:sub(1, header_end - 1) or response
    local body = header_end and response:sub(header_end + 4) or ""

    if has_dlink_header(headers) then
        log_info("HTTP %s:%d D-Link header confirmed", target.ip, target.port)
        return "D-Link header confirmed"
    end

    if has_dlink_body(body) then
        log_info("HTTP %s:%d D-Link brand string found in body", target.ip, target.port)
        return "D-Link brand string confirmed (body)"
    end

    log_debug("HTTP %s:%d D-Link not found", target.ip, target.port)
    return "D-Link not found"
end

return {portrule = portrule, action = action}