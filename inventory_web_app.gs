/*
 * Smart Line inventory API for Google Apps Script.
 *
 * Deploy this file as a Web App which executes as the Sheet owner.  It is the
 * only component allowed to write the inventory Sheet.  The Raspberry Pi calls
 * doPost() over HTTPS; the ESP32 never receives a Google credential or URL.
 *
 * Required Script Properties (Project settings -> Script properties):
 *   INVENTORY_SPREADSHEET_ID : the ID in the Google Sheet URL
 *   API_TOKEN                : a long random secret shared only with the Pi
 *
 * Optional Script Properties:
 *   INVENTORY_SHEET          : Inventory (default)
 *   DELIVERY_LOG_SHEET       : DeliveryLog (default)
 */

const INVENTORY_HEADERS = {
  warehouse: ['warehouse', 'warehouseid', 'kho', 'makho'],
  quantity: ['quantity', 'stock', 'inventory', 'soluong', 'tonkho'],
  capacity: ['capacity', 'max', 'succhua', 'gioihan'],
};

const DELIVERY_LOG_HEADERS = [
  'Mã đơn',
  'Kho',
  'Thời gian giao nhận',
  'Số lượng trước',
  'Số lượng sau',
  'Trạng thái',
];

// Keep the old schema readable so deployment and migration are independent.
const DELIVERY_LOG_LEGACY_HEADERS = [
  'order_id',
  'warehouse',
  'completed_at',
  'quantity_before',
  'quantity_after',
  'status',
];

const DELIVERY_PENDING_LABEL = 'Chờ ghi nhận';
const DELIVERY_COMMITTED_LABEL = 'Đã ghi nhận';

function deliveryState_(value) {
  const normalized = normalizeHeader_(value);
  if (normalized === 'pending' || normalized === 'choghinhan') return 'pending';
  if (normalized === 'committed' || normalized === 'daghinhan') return 'committed';
  return null;
}

// Run once while the robot is idle. Only headers and known state labels change;
// order ids, warehouses, dates, quantities and extra columns stay untouched.
function setupVietnameseDeliveryLog() {
  const config = getConfig_();
  const lock = LockService.getScriptLock();
  lock.waitLock(10000);
  try {
    const sheet = getDeliveryLogSheet_(config);
    const rows = sheet.getLastRow() > 1
      ? sheet.getRange(2, 1, sheet.getLastRow() - 1, DELIVERY_LOG_HEADERS.length).getValues() : [];
    const updates = [];
    rows.forEach(function(row, index) {
      if (!String(row[0] || '').trim()) return;
      const state = deliveryState_(row[5]);
      if (!state) throw new Error('Unknown delivery status at row ' + (index + 2) + '. Migration stopped.');
      updates.push({ row: index + 2, value: state === 'committed' ? DELIVERY_COMMITTED_LABEL : DELIVERY_PENDING_LABEL });
    });
    sheet.getRange(1, 1, 1, DELIVERY_LOG_HEADERS.length).setValues([DELIVERY_LOG_HEADERS]).setWrap(true);
    updates.forEach(function(update) { sheet.getRange(update.row, 6).setValue(update.value); });
    sheet.setFrozenRows(1);
    [260, 90, 210, 140, 140, 160].forEach(function(width, index) { sheet.setColumnWidth(index + 1, width); });
    SpreadsheetApp.flush();
  } finally {
    lock.releaseLock();
  }
}

const DELIVERY_TIME_HEADER = 'Thời gian giao nhận';
const DELIVERY_TIME_FORMAT = 'dd/MM/yyyy HH:mm:ss';

// Run once in the editor after updating the script. This does not change stock
// or invent times for older deliveries. New completions also add the column if
// it is missing. The spreadsheet timezone controls native Date display.
function setupDeliveryTimeColumn() {
  const config = getConfig_();
  const lock = LockService.getScriptLock();
  lock.waitLock(10000);
  try {
    const spreadsheet = SpreadsheetApp.openById(config.spreadsheetId);
    spreadsheet.setSpreadsheetTimeZone('Asia/Ho_Chi_Minh');
    ensureDeliveryTimeColumn_(openInventorySheet_(config));
    getDeliveryLogSheet_(config);
    SpreadsheetApp.flush();
  } finally {
    lock.releaseLock();
  }
}

function ensureDeliveryTimeColumn_(sheet) {
  const lastColumn = sheet.getLastColumn();
  const headers = sheet.getRange(1, 1, 1, lastColumn).getValues()[0];
  const aliases = ['thoigiangiaonhan', 'thoigiannhanhang', 'lastdeliveryat', 'receivedat'];
  const matches = [];
  headers.forEach(function(header, index) {
    if (aliases.indexOf(normalizeHeader_(header)) !== -1) matches.push(index + 1);
  });
  if (matches.length > 1) throw new Error('Inventory has duplicate delivery time columns.');
  const column = matches.length ? matches[0] : lastColumn + 1;
  if (!matches.length) {
    if (column > sheet.getMaxColumns()) sheet.insertColumnAfter(lastColumn);
    sheet.getRange(1, column).setValue(DELIVERY_TIME_HEADER);
  }
  sheet.getRange(2, column, Math.max(1, sheet.getMaxRows() - 1), 1).setNumberFormat(DELIVERY_TIME_FORMAT);
  sheet.setColumnWidth(column, 210);
  return column;
}

function doGet() {
  return json_({ ok: false, error: 'Use POST with a JSON body.' });
}

function doPost(e) {
  try {
    const request = parseRequest_(e);
    const config = getConfig_();
    assertAuthorized_(request, config);

    const action = String(request.action || '').trim().toLowerCase();
    if (action === 'all') {
      return json_({ ok: true, warehouses: readAllWarehouses_(config) });
    }
    if (action === 'status') {
      return json_({
        ok: true,
        warehouse: readWarehouse_(config, requiredWarehouse_(request)).status,
      });
    }
    if (action === 'complete') {
      return json_(completeDelivery_(config, request));
    }
    return json_({ ok: false, error: 'Unsupported action.' });
  } catch (error) {
    // ContentService responses do not support custom HTTP status codes.  The
    // Pi therefore checks this explicit `ok` field before acknowledging ESP32.
    return json_({ ok: false, error: safeError_(error) });
  }
}

function parseRequest_(e) {
  if (!e || !e.postData || !e.postData.contents) {
    throw new Error('A JSON POST body is required.');
  }
  let request;
  try {
    request = JSON.parse(e.postData.contents);
  } catch (error) {
    throw new Error('Request body is not valid JSON.');
  }
  if (!request || Array.isArray(request) || typeof request !== 'object') {
    throw new Error('Request JSON must be an object.');
  }
  return request;
}

function getConfig_() {
  const properties = PropertiesService.getScriptProperties();
  const spreadsheetId = String(properties.getProperty('INVENTORY_SPREADSHEET_ID') || '').trim();
  const apiToken = String(properties.getProperty('API_TOKEN') || '').trim();
  if (!spreadsheetId) {
    throw new Error('Missing Script Property INVENTORY_SPREADSHEET_ID.');
  }
  if (!apiToken) {
    throw new Error('Missing Script Property API_TOKEN.');
  }
  return {
    spreadsheetId: spreadsheetId,
    apiToken: apiToken,
    inventorySheet: String(properties.getProperty('INVENTORY_SHEET') || 'Inventory').trim(),
    deliveryLogSheet: String(properties.getProperty('DELIVERY_LOG_SHEET') || 'DeliveryLog').trim(),
  };
}

function assertAuthorized_(request, config) {
  // Apps Script Web Apps do not expose arbitrary HTTP headers to doPost().
  // The secret is therefore sent in the HTTPS JSON body, never in a URL.
  if (String(request.token || '') !== config.apiToken) {
    throw new Error('Unauthorized request.');
  }
}

function requiredWarehouse_(request) {
  const warehouse = String(request.warehouse || '').trim().toUpperCase();
  if (!warehouse) {
    throw new Error('warehouse is required.');
  }
  return warehouse;
}

function requiredOrderId_(request) {
  const orderId = String(request.order_id || '').trim();
  if (!orderId) {
    throw new Error('order_id is required.');
  }
  return orderId;
}

function openInventorySheet_(config) {
  const spreadsheet = SpreadsheetApp.openById(config.spreadsheetId);
  const sheet = spreadsheet.getSheetByName(config.inventorySheet);
  if (!sheet) {
    throw new Error('Inventory worksheet was not found: ' + config.inventorySheet);
  }
  return sheet;
}

function headerIndexes_(headers) {
  const indexes = {};
  headers.forEach(function(header, index) {
    const normalized = normalizeHeader_(header);
    Object.keys(INVENTORY_HEADERS).forEach(function(field) {
      if (INVENTORY_HEADERS[field].indexOf(normalized) !== -1) {
        indexes[field] = index;
      }
    });
  });
  const missing = Object.keys(INVENTORY_HEADERS).filter(function(field) {
    return indexes[field] === undefined;
  });
  if (missing.length) {
    throw new Error('Inventory is missing columns: ' + missing.join(', '));
  }
  return indexes;
}

function normalizeHeader_(value) {
  return String(value || '')
    .replace(/[đĐ]/g, 'd')
    .normalize('NFD')
    .replace(/[\u0300-\u036f]/g, '')
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '');
}

function wholeNumber_(value, fieldName) {
  const number = Number(String(value).trim());
  if (!Number.isInteger(number) || number < 0) {
    throw new Error(fieldName + ' must be a non-negative whole number.');
  }
  return number;
}

function makeStatus_(warehouse, quantity, capacity) {
  return {
    warehouse: warehouse,
    quantity: quantity,
    capacity: capacity,
    available: Math.max(0, capacity - quantity),
    is_full: quantity >= capacity,
  };
}

function readInventory_(config) {
  const sheet = openInventorySheet_(config);
  const values = sheet.getDataRange().getValues();
  if (values.length < 2) {
    throw new Error('Inventory worksheet has no warehouse rows.');
  }
  const columns = headerIndexes_(values[0]);
  const records = {};
  for (let rowIndex = 1; rowIndex < values.length; rowIndex += 1) {
    const row = values[rowIndex];
    const warehouse = String(row[columns.warehouse] || '').trim().toUpperCase();
    if (!warehouse) {
      continue;
    }
    if (records[warehouse]) {
      throw new Error('Duplicate warehouse code in Inventory: ' + warehouse);
    }
    const quantity = wholeNumber_(row[columns.quantity], 'quantity');
    const capacity = wholeNumber_(row[columns.capacity], 'capacity');
    records[warehouse] = {
      rowNumber: rowIndex + 1,
      status: makeStatus_(warehouse, quantity, capacity),
    };
  }
  return { sheet: sheet, columns: columns, records: records };
}

function readAllWarehouses_(config) {
  const inventory = readInventory_(config);
  const statuses = {};
  Object.keys(inventory.records).forEach(function(warehouse) {
    statuses[warehouse] = inventory.records[warehouse].status;
  });
  return statuses;
}

function readWarehouse_(config, warehouse) {
  const inventory = readInventory_(config);
  const record = inventory.records[warehouse];
  if (!record) {
    throw new Error('Warehouse was not found: ' + warehouse);
  }
  return {
    sheet: inventory.sheet,
    columns: inventory.columns,
    rowNumber: record.rowNumber,
    status: record.status,
  };
}

function getDeliveryLogSheet_(config) {
  const spreadsheet = SpreadsheetApp.openById(config.spreadsheetId);
  let sheet = spreadsheet.getSheetByName(config.deliveryLogSheet);
  if (!sheet) {
    sheet = spreadsheet.insertSheet(config.deliveryLogSheet);
    sheet.getRange(1, 1, 1, DELIVERY_LOG_HEADERS.length).setValues([DELIVERY_LOG_HEADERS]);
    sheet.setFrozenRows(1);
    sheet.getRange(2, 3, Math.max(1, sheet.getMaxRows() - 1), 1).setNumberFormat(DELIVERY_TIME_FORMAT);
    return sheet;
  }
  const headers = sheet.getRange(1, 1, 1, DELIVERY_LOG_HEADERS.length).getValues()[0];
  const valid = DELIVERY_LOG_HEADERS.every(function(header, index) {
    const normalized = normalizeHeader_(headers[index]);
    return normalized === normalizeHeader_(header) || normalized === normalizeHeader_(DELIVERY_LOG_LEGACY_HEADERS[index]);
  });
  if (!valid) {
    throw new Error('Delivery log has unexpected headers.');
  }
  sheet.getRange(2, 3, Math.max(1, sheet.getMaxRows() - 1), 1).setNumberFormat(DELIVERY_TIME_FORMAT);
  return sheet;
}

function findDelivery_(logSheet, orderId) {
  if (logSheet.getLastRow() < 2) {
    return null;
  }
  const orderIdRange = logSheet.getRange(2, 1, logSheet.getLastRow() - 1, 1);
  const match = orderIdRange.createTextFinder(orderId).matchEntireCell(true).findNext();
  if (!match) {
    return null;
  }
  return {
    rowNumber: match.getRow(),
    values: logSheet.getRange(match.getRow(), 1, 1, DELIVERY_LOG_HEADERS.length).getValues()[0],
  };
}

function appendPendingDelivery_(logSheet, orderId, warehouse, quantityBefore) {
  logSheet.appendRow([orderId, warehouse, new Date(), quantityBefore, '', DELIVERY_PENDING_LABEL]);
  SpreadsheetApp.flush();
  return logSheet.getLastRow();
}

function markDeliveryCommitted_(logSheet, rowNumber, quantityAfter) {
  logSheet.getRange(rowNumber, 5, 1, 2).setValues([[quantityAfter, DELIVERY_COMMITTED_LABEL]]);
  SpreadsheetApp.flush();
}

function finishPendingDelivery_(config, logSheet, logRow, warehouse, quantityBefore) {
  // Reuse the first receipt time from the durable log even after a retry.
  const receivedAt = logSheet.getRange(logRow, 3).getValues()[0][0];
  if (!(receivedAt instanceof Date) || !Number.isFinite(receivedAt.getTime())) {
    throw new Error('Delivery log completed_at must contain a valid date.');
  }
  const record = readWarehouse_(config, warehouse);
  const timeColumn = ensureDeliveryTimeColumn_(record.sheet);
  const expectedAfter = quantityBefore + 1;
  let quantityAfter = record.status.quantity;

  // If the script stopped after the inventory write but before the log was
  // marked committed, the current quantity is already at least expectedAfter.
  // In that case retrying must only finish the log, never add a second item.
  if (quantityAfter < expectedAfter) {
    quantityAfter += 1;
    record.sheet.getRange(record.rowNumber, record.columns.quantity + 1).setValue(quantityAfter);
    SpreadsheetApp.flush();
  }
  record.sheet.getRange(record.rowNumber, timeColumn).setValue(receivedAt);
  SpreadsheetApp.flush();
  markDeliveryCommitted_(logSheet, logRow, quantityAfter);
  return makeStatus_(warehouse, quantityAfter, record.status.capacity);
}

function completeDelivery_(config, request) {
  const warehouse = requiredWarehouse_(request);
  const orderId = requiredOrderId_(request);
  const lock = LockService.getScriptLock();
  lock.waitLock(10000);
  try {
    const logSheet = getDeliveryLogSheet_(config);
    const existing = findDelivery_(logSheet, orderId);
    if (existing) {
      const loggedWarehouse = String(existing.values[1] || '').trim().toUpperCase();
      if (loggedWarehouse !== warehouse) {
        throw new Error('order_id belongs to a different warehouse.');
      }
      const state = deliveryState_(existing.values[5]);
      if (!state) throw new Error('Unknown delivery status. Refusing to modify inventory.');
      if (state === 'committed') {
        return { ok: true, duplicate: true, warehouse: readWarehouse_(config, warehouse).status };
      }
      const quantityBefore = wholeNumber_(existing.values[3], 'quantity_before');
      return {
        ok: true,
        duplicate: false,
        recovered: true,
        warehouse: finishPendingDelivery_(config, logSheet, existing.rowNumber, warehouse, quantityBefore),
      };
    }

    const record = readWarehouse_(config, warehouse);
    const logRow = appendPendingDelivery_(logSheet, orderId, warehouse, record.status.quantity);
    return {
      ok: true,
      duplicate: false,
      warehouse: finishPendingDelivery_(config, logSheet, logRow, warehouse, record.status.quantity),
    };
  } finally {
    lock.releaseLock();
  }
}

function json_(value) {
  return ContentService.createTextOutput(JSON.stringify(value))
    .setMimeType(ContentService.MimeType.JSON);
}

function safeError_(error) {
  const message = error && error.message ? String(error.message) : 'Request failed.';
  return message.length > 300 ? message.slice(0, 300) : message;
}
