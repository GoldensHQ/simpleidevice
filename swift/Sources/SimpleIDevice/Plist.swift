import CSimpleIDevice
import Foundation

/// A property list value with the same types libplist exposes.
public enum PlistValue: Equatable, Sendable {
    case string(String)
    case integer(Int64)
    case real(Double)
    case boolean(Bool)
    case date(Date)
    case data(Data)
    case array([PlistValue])
    case dictionary([String: PlistValue])
    case uid(UInt64)
    case null

    /// Reads a string value.
    public var stringValue: String? {
        if case .string(let value) = self { return value }
        return nil
    }

    /// Reads an integer value.
    public var intValue: Int64? {
        if case .integer(let value) = self { return value }
        return nil
    }

    /// Reads a real value.
    public var doubleValue: Double? {
        switch self {
        case .real(let value): return value
        case .integer(let value): return Double(value)
        default: return nil
        }
    }

    /// Reads a boolean value.
    public var boolValue: Bool? {
        if case .boolean(let value) = self { return value }
        return nil
    }

    /// Reads an array value.
    public var arrayValue: [PlistValue]? {
        if case .array(let value) = self { return value }
        return nil
    }

    /// Reads a dictionary value.
    public var dictionaryValue: [String: PlistValue]? {
        if case .dictionary(let value) = self { return value }
        return nil
    }

    /// Dictionary lookup; nil for other value kinds.
    public subscript(key: String) -> PlistValue? {
        dictionaryValue?[key]
    }

    /// Convenience initialiser from common Swift values.
    public init(_ value: Any) {
        switch value {
        case let string as String:
            self = .string(string)
        case let boolean as Bool:
            self = .boolean(boolean)
        case let integer as Int:
            self = .integer(Int64(integer))
        case let integer as Int64:
            self = .integer(integer)
        case let double as Double:
            self = .real(double)
        case let float as Float:
            self = .real(Double(float))
        case let data as Data:
            self = .data(data)
        case let date as Date:
            self = .date(date)
        case let array as [PlistValue]:
            self = .array(array)
        case let array as [Any]:
            self = .array(array.map { PlistValue($0) })
        case let dictionary as [String: PlistValue]:
            self = .dictionary(dictionary)
        case let dictionary as [String: Any]:
            self = .dictionary(dictionary.mapValues { PlistValue($0) })
        default:
            self = .null
        }
    }

    /// Converts a libplist node. The node is freed when `free` is true.
    public static func fromPlist(_ node: plist_t?, free: Bool = false) throws -> PlistValue {
        guard let node else { return .null }
        defer {
            if free { plist_free(node) }
        }
        return try convert(node)
    }

    /// Takes ownership of a libplist node, converts it and frees it.
    public static func take(_ node: plist_t?) throws -> PlistValue {
        try fromPlist(node, free: true)
    }

    private static func convert(_ node: plist_t) throws -> PlistValue {
        let type = plist_get_node_type(node)
        switch type {
        case PLIST_STRING, PLIST_KEY:
            var raw: UnsafeMutablePointer<CChar>? = nil
            plist_get_string_val(node, &raw)
            guard let raw else { return .string("") }
            defer { plist_mem_free(raw) }
            return .string(String(cString: raw))
        case PLIST_INT:
            var value: Int64 = 0
            plist_get_int_val(node, &value)
            return .integer(value)
        case PLIST_REAL:
            var value: Double = 0
            plist_get_real_val(node, &value)
            return .real(value)
        case PLIST_BOOLEAN:
            var value: UInt8 = 0
            plist_get_bool_val(node, &value)
            return .boolean(value != 0)
        case PLIST_DATE:
            var seconds: Int64 = 0
            plist_get_unix_date_val(node, &seconds)
            return .date(Date(timeIntervalSince1970: TimeInterval(seconds)))
        case PLIST_DATA:
            var raw: UnsafeMutablePointer<CChar>? = nil
            var length: UInt64 = 0
            plist_get_data_val(node, &raw, &length)
            guard let raw else { return .data(Data()) }
            defer { plist_mem_free(raw) }
            return .data(Data(bytes: raw, count: Int(length)))
        case PLIST_ARRAY:
            let count = plist_array_get_size(node)
            var items: [PlistValue] = []
            items.reserveCapacity(Int(count))
            for index in 0..<count {
                if let item = plist_array_get_item(node, index) {
                    items.append(try convert(item))
                } else {
                    items.append(.null)
                }
            }
            return .array(items)
        case PLIST_DICT:
            var result: [String: PlistValue] = [:]
            var iterator: plist_dict_iter? = nil
            plist_dict_new_iter(node, &iterator)
            if iterator != nil {
                while true {
                    var key: UnsafeMutablePointer<CChar>? = nil
                    var value: plist_t? = nil
                    plist_dict_next_item(node, iterator, &key, &value)
                    guard let key else { break }
                    let name = String(cString: key)
                    plist_mem_free(key)
                    if let value {
                        result[name] = try convert(value)
                    }
                }
            }
            return .dictionary(result)
        case PLIST_UID:
            var value: UInt64 = 0
            plist_get_uid_val(node, &value)
            return .uid(value)
        default:
            return .null
        }
    }

    /// Creates a new libplist node. The caller must free it with plist_free().
    public func toPlist() throws -> plist_t {
        switch self {
        case .string(let value):
            guard let node = plist_new_string(value) else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist string")
            }
            return node
        case .integer(let value):
            guard let node = plist_new_int(value) else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist integer")
            }
            return node
        case .real(let value):
            guard let node = plist_new_real(value) else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist real")
            }
            return node
        case .boolean(let value):
            guard let node = plist_new_bool(value ? 1 : 0) else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist boolean")
            }
            return node
        case .date(let value):
            guard let node = plist_new_unix_date(Int64(value.timeIntervalSince1970)) else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist date")
            }
            return node
        case .data(let value):
            let node: plist_t? = value.withUnsafeBytes { raw in
                if value.isEmpty {
                    return plist_new_data(nil, 0)
                }
                let pointer = raw.bindMemory(to: CChar.self).baseAddress
                return plist_new_data(pointer, UInt64(value.count))
            }
            guard let node else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate plist data")
            }
            return node
        case .array(let values):
            guard let node = plist_new_array() else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist array")
            }
            for value in values {
                plist_array_append_item(node, try value.toPlist())
            }
            return node
        case .dictionary(let values):
            guard let node = plist_new_dict() else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist dictionary")
            }
            for (key, value) in values {
                plist_dict_set_item(node, key, try value.toPlist())
            }
            return node
        case .uid(let value):
            guard let node = plist_new_uid(value) else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist uid")
            }
            return node
        case .null:
            guard let node = plist_new_null() else {
                throw SimpleIDeviceError(code: SID_E_NO_MEMORY, message: "could not allocate a plist null")
            }
            return node
        }
    }
}
