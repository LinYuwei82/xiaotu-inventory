// @ts-check
/* 前端边界数据类型（仅 JSDoc，无运行时导出）。
 * 约定：跨模块传递的 API 响应、单据、库存与往来结构在这里定义一次，
 * 各模块用 import("./types.js").Xxx 引用；内部实现不强制标注。
 */

/**
 * 后端错误响应体（4xx/5xx 时 apiRequest 会抛 Error，附加这些字段）。
 * @typedef {Object} ApiErrorBody
 * @property {string} [code] 业务错误码，如 MANIFEST_URL_INSECURE
 * @property {string} [error] 错误码（部分接口使用 error 字段）
 * @property {string} [message] 可直接展示的中文提示
 */

/**
 * 未收窄的通用 API 返回；具体接口请用下面的行类型（DocLine、StockRow 等）收窄。
 * @typedef {any} ApiResult
 */

/**
 * apiRequest 抛出的错误：除 message 外还带网络/HTTP 状态与业务错误码。
 * @typedef {Error & {network?: boolean, timedOut?: boolean, status?: number, code?: string}} ApiError
 */

/**
 * 商品档案。
 * @typedef {Object} ItemRow
 * @property {number} id
 * @property {string} name
 * @property {string} [spec]
 * @property {string} [unit]
 * @property {string} [barcode]
 * @property {number} [category_id]
 * @property {number} [default_price]
 * @property {number} [sale_price]
 * @property {number} [purchase_price]
 * @property {number} [stock]
 * @property {boolean|number} [enabled]
 * @property {Record<string, any>} [extra]
 */

/**
 * 单据/订单表头。document 与 order 共用同一套字段。
 * @typedef {Object} DocHeader
 * @property {number} [id]
 * @property {string} [doc_no]
 * @property {string} [doc_type]
 * @property {string} [doc_date]
 * @property {number} [partner_id]
 * @property {string} [partner_name]
 * @property {number} [warehouse_id]
 * @property {string} [warehouse_name]
 * @property {string} [status]
 * @property {string} [remark]
 * @property {number} [total_qty]
 * @property {number} [total_amount]
 */

/**
 * 单据/订单明细行。
 * @typedef {Object} DocLine
 * @property {number} [id]
 * @property {number} [item_id]
 * @property {string} [item_name]
 * @property {string} [spec]
 * @property {string} [unit]
 * @property {number} [qty]
 * @property {number} [price]
 * @property {number} [amount]
 * @property {number} [price_cents]
 * @property {number} [adjust_cents]
 * @property {string} [adjust_reason]
 * @property {number} [tax_rate_bp]
 * @property {boolean} [price_includes_tax]
 * @property {string} [remark]
 */

/**
 * 库存查询行。
 * @typedef {Object} StockRow
 * @property {number} [item_id]
 * @property {string} [item_name]
 * @property {string} [spec]
 * @property {string} [unit]
 * @property {number} [warehouse_id]
 * @property {string} [warehouse_name]
 * @property {number} [qty]
 */

/**
 * 应收/应付明细。
 * @typedef {Object} ArApEntry
 * @property {number} [id]
 * @property {number} [partner_id]
 * @property {string} [partner_name]
 * @property {"ar"|"ap"|string} [direction]
 * @property {number} [amount]
 * @property {number} [settled_amount]
 * @property {string} [entry_date]
 * @property {string} [due_date]
 * @property {string} [doc_no]
 * @property {string} [remark]
 */

/**
 * 更新清单（v2）摘要；仅前端展示与诊断使用。
 * @typedef {Object} UpdateManifest
 * @property {string} version
 * @property {number} build
 * @property {string} [channel]
 * @property {number} [rollout_percent]
 * @property {string} [published_at]
 * @property {Record<string, any>} [artifacts]
 */

export {};
