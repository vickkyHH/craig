#include "websocket_server.hpp"
#include <iostream>

WebSocketServer::WebSocketServer() : port_(8080) {
}

WebSocketServer::~WebSocketServer() {
    stop();
}

bool WebSocketServer::initialize(int port) {
    port_ = port;
    
    try {
        // Set logging to only show errors
        ws_server_.set_access_channels(websocketpp::log::alevel::none);
        ws_server_.set_error_channels(websocketpp::log::elevel::all);
        
        // Initialize ASIO
        ws_server_.init_asio();
        
        // Set message handler
        ws_server_.set_message_handler([this](connection_hdl hdl, message_ptr msg) {
            onMessage(hdl, msg);
        });
        
        // Set connection handlers
        ws_server_.set_open_handler([this](connection_hdl hdl) {
            onOpen(hdl);
        });
        
        ws_server_.set_close_handler([this](connection_hdl hdl) {
            onClose(hdl);
        });
        
        ws_server_.set_fail_handler([this](connection_hdl hdl) {
            onFail(hdl);
        });
        
        // Set reuse address
        ws_server_.set_reuse_addr(true);
        
        // Listen on the specified port
        ws_server_.listen(port);
        ws_server_.start_accept();
        
        std::cout << "WebSocket server initialized on port " << port << std::endl;
        return true;
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to initialize WebSocket server: " << e.what() << std::endl;
        return false;
    }
}

void WebSocketServer::start() {
    if (running_.load()) {
        return; // Already running
    }
    
    running_.store(true);
    should_stop_.store(false);
    
    // Start server in a separate thread
    server_thread_ = std::thread(&WebSocketServer::serverWorker, this);
    
    std::cout << "WebSocket server started on port " << port_ << std::endl;
}

void WebSocketServer::stop() {
    if (!running_.load()) {
        return;
    }
    
    should_stop_.store(true);
    running_.store(false);
    
    // Stop the server
    ws_server_.stop();
    
    // Join the server thread
    if (server_thread_.joinable()) {
        server_thread_.join();
    }
    
    // Clear connections
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        connections_.clear();
    }
    
    std::cout << "WebSocket server stopped" << std::endl;
}

void WebSocketServer::broadcastMessage(const nlohmann::json& message) {
    std::string message_str = message.dump();
    
    std::lock_guard<std::mutex> lock(connections_mutex_);
    for (auto hdl : connections_) {
        try {
            ws_server_.send(hdl, message_str, websocketpp::frame::opcode::text);
        } catch (const std::exception& e) {
            std::cerr << "Failed to send message to client: " << e.what() << std::endl;
        }
    }
}

void WebSocketServer::sendMessage(connection_hdl hdl, const nlohmann::json& message) {
    try {
        std::string message_str = message.dump();
        ws_server_.send(hdl, message_str, websocketpp::frame::opcode::text);
    } catch (const std::exception& e) {
        std::cerr << "Failed to send message to specific client: " << e.what() << std::endl;
    }
}

size_t WebSocketServer::getConnectionCount() const {
    std::lock_guard<std::mutex> lock(connections_mutex_);
    return connections_.size();
}

void WebSocketServer::onOpen(connection_hdl hdl) {
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        connections_.insert(hdl);
    }
    
    std::cout << "WebSocket client connected. Total connections: " << getConnectionCount() << std::endl;
    
    // Send welcome message
    nlohmann::json welcome = {
        {"type", "welcome"},
        {"message", "Connected to Craig Audio Service"},
        {"version", "1.0.0"}
    };
    sendMessage(hdl, welcome);
}

void WebSocketServer::onClose(connection_hdl hdl) {
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        connections_.erase(hdl);
    }
    
    std::cout << "WebSocket client disconnected. Total connections: " << getConnectionCount() << std::endl;
}

void WebSocketServer::onMessage(connection_hdl hdl, message_ptr msg) {
    try {
        std::string payload = msg->get_payload();
        
        // Parse JSON message
        nlohmann::json json_msg = nlohmann::json::parse(payload);
        
        // Add connection handle to the message for potential responses
        json_msg["_connection_hdl"] = reinterpret_cast<uintptr_t>(hdl.lock().get());
        
        // Call the message handler
        if (message_handler_) {
            message_handler_(json_msg.dump());
        }
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to process WebSocket message: " << e.what() << std::endl;
        
        // Send error response
        nlohmann::json error_response = {
            {"type", "error"},
            {"message", "Failed to process message"},
            {"error", e.what()}
        };
        sendMessage(hdl, error_response);
    }
}

void WebSocketServer::onFail(connection_hdl hdl) {
    std::cout << "WebSocket connection failed" << std::endl;
    
    // Remove from connections if it was added
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        connections_.erase(hdl);
    }
}

void WebSocketServer::serverWorker() {
    try {
        // Run the server
        ws_server_.run();
    } catch (const std::exception& e) {
        std::cerr << "WebSocket server error: " << e.what() << std::endl;
    }
    
    running_.store(false);
}