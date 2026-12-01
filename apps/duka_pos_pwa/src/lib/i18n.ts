export type Locale = "en" | "sw";

export interface Dictionary {
  appTitle: string;
  shopSubline: string;
  navPos: string;
  navDeni: string;
  navKra: string;
  navRestock: string;
  langLabel: string;
  statusOffline: string;
  statusOnline: string;
  syncQueueLabel: string;
  syncNow: string;
  syncing: string;
  lastLatency: string;
  kpiSalesToday: string;
  kpiKraReserve: string;
  kpiCustomerDeni: string;
  kpiPendingRestock: string;
  quickKadogoTitle: string;
  quickKadogoHint: string;
  searchPlaceholder: string;
  breakBulkPack: string;
  bulkPackLabel: string;
  kadogoLabel: string;
  inStock: string;
  lowStock: string;
  outOfStock: string;
  unitPrice: string;
  nonBindingRrp: string;
  editPrice: string;
  savePrice: string;
  cartTitle: string;
  cartEmpty: string;
  checkoutCash: string;
  checkoutMpesa: string;
  checkoutDeni: string;
  selectDeniCustomer: string;
  clearCart: string;
  totalPayable: string;
  kraShareNote: string;
  merkleChainTitle: string;
  merkleChainValid: string;
  merkleHeadLabel: string;
  receiptConfirmed: string;
  deniLedgerTitle: string;
  addCustomerDeniTitle: string;
  customerName: string;
  customerPhone: string;
  dueDate: string;
  addTabCustomer: string;
  sendSmsReminder: string;
  smsQueuedNotice: string;
  recordRepayment: string;
  kraVaultTitle: string;
  kraRateNotice: string;
  kraGrossSales: string;
  kraTaxAccrued: string;
  kraEtimsSynced: string;
  restockTitle: string;
  restockSubtitle: string;
  approveRestockCart: string;
  restockApproved: string;
  stockoutRisk48h: string;
  safetyStock: string;
  recommendedPacks: string;
  cakIsolationNote: string;
}

export const DICTIONARY: Record<Locale, Dictionary> = {
  en: {
    appTitle: "SHOPY Duka Terminal",
    shopSubline: "Zimmerman Ward • Pro Anchor POS & Ledger",
    navPos: "Counter POS",
    navDeni: "Customer Deni",
    navKra: "KRA Tax Vault",
    navRestock: "Restock B2B",
    langLabel: "Kiswahili",
    statusOffline: "OFFLINE MODE (LOCAL LEDGER)",
    statusOnline: "ONLINE • SYNC READY",
    syncQueueLabel: "Outbox Queue",
    syncNow: "Sync Outbox",
    syncing: "Syncing...",
    lastLatency: "Local Write",
    kpiSalesToday: "Today's Sales",
    kpiKraReserve: "KRA 1.5% Reserve",
    kpiCustomerDeni: "Customer Deni",
    kpiPendingRestock: "Draft Restock",
    quickKadogoTitle: "Kadogo Quick-Tap Keys (One-Handed)",
    quickKadogoHint: "Instant micro-sale counter keys (48px+ targets)",
    searchPlaceholder: "Scan GTIN barcode or search SKU name...",
    breakBulkPack: "Break 1 Bulk Pack",
    bulkPackLabel: "Bulk Parent",
    kadogoLabel: "Kadogo Loose",
    inStock: "In Stock",
    lowStock: "Low Stock",
    outOfStock: "Out of Stock",
    unitPrice: "Your Retail Price",
    nonBindingRrp: "Non-Binding Recommended Retail Price (RRP)",
    editPrice: "Edit Price",
    savePrice: "Save",
    cartTitle: "Active Counter Basket",
    cartEmpty: "Tap a SKU or KES 10 / 20 / 50 kadogo key to begin sale.",
    checkoutCash: "Cash Sale",
    checkoutMpesa: "M-PESA Buy Goods",
    checkoutDeni: "Post to Deni",
    selectDeniCustomer: "Customer Tab for Deni",
    clearCart: "Clear",
    totalPayable: "Total Payable",
    kraShareNote: "1.5% KRA TOT Reserve Provision",
    merkleChainTitle: "Offline Merkle Receipt Audit Chain",
    merkleChainValid: "SHA-256 Chain Verified",
    merkleHeadLabel: "Chain Head",
    receiptConfirmed: "Posted to Local Ledger",
    deniLedgerTitle: "Digital Deni Customer Tab Ledger",
    addCustomerDeniTitle: "Register Manual Customer Tab (Zero Contact Scraping)",
    customerName: "Customer Name",
    customerPhone: "MSISDN (+2547...)",
    dueDate: "Due Date",
    addTabCustomer: "Create Deni Tab",
    sendSmsReminder: "Send SMS Reminder",
    smsQueuedNotice: "Bilingual SMS reminder queued via Africa's Talking adapter",
    recordRepayment: "Repay KES 50",
    kraVaultTitle: "KRA eTIMS & 1.5% Turnover Tax Sub-Wallet",
    kraRateNotice: "Provisioned strictly in exact integer KES cents at 1.50% of taxable sales.",
    kraGrossSales: "Taxable Gross Sales",
    kraTaxAccrued: "Accrued 1.5% TOT",
    kraEtimsSynced: "eTIMS Queue Status",
    restockTitle: "Agiza Stoo • Draft B2B Restock Cart",
    restockSubtitle: "Auto-populated from 48-72h stochastic stockout probabilities",
    approveRestockCart: "Approve B2B Restock Order",
    restockApproved: "B2B Restock Order Approved & Queued",
    stockoutRisk48h: "48h Stockout Risk",
    safetyStock: "Safety Stock",
    recommendedPacks: "Packs",
    cakIsolationNote: "CAK Section 21(4) Chinese Wall: You set prices independently. Competitor shop prices are never visible.",
  },
  sw: {
    appTitle: "SHOPY Terminal ya Duka",
    shopSubline: "Kata ya Zimmerman • POS ya Nje ya Mtandao",
    navPos: "Mauzo ya Leo",
    navDeni: "Deni la Wateja",
    navKra: "Akiba ya KRA",
    navRestock: "Agiza Stoo",
    langLabel: "English",
    statusOffline: "NJE YA MTANDAO (REKODI ZA NDANI)",
    statusOnline: "MTANDAONI • TAYARI KUTUMA",
    syncQueueLabel: "Foleni ya Kutuma",
    syncNow: "Tuma Rekodi",
    syncing: "Inatuma...",
    lastLatency: "Kasi ya POS",
    kpiSalesToday: "Mauzo ya Leo",
    kpiKraReserve: "Akiba ya KRA (1.5%)",
    kpiCustomerDeni: "Deni la Wateja",
    kpiPendingRestock: "Agiza Stoo (Rasimu)",
    quickKadogoTitle: "Vibonye vya Kadogo (Mkono Mmoja)",
    quickKadogoHint: "Mauzo ya haraka ya rejareja (48px+)",
    searchPlaceholder: "Skani msimbo wa GTIN au tafuta bidhaa...",
    breakBulkPack: "Fungua Gunia/Kreti 1",
    bulkPackLabel: "Mzigo Mkubwa",
    kadogoLabel: "Kadogo Rejareja",
    inStock: "Ipo Stoo",
    lowStock: "Stoo Inapungua",
    outOfStock: "Imeisha Stoo",
    unitPrice: "Bei Yako ya Duka",
    nonBindingRrp: "Bei Elekezi Isiyolazimisha (RRP)",
    editPrice: "Badili Bei",
    savePrice: "Hifadhi",
    cartTitle: "Kikapu cha Mteja",
    cartEmpty: "Bonyeza bidhaa au kadogo ya KES 10 / 20 / 50 kuanza mauzo.",
    checkoutCash: "Malipo ya Taslimu",
    checkoutMpesa: "M-PESA Buy Goods",
    checkoutDeni: "Weka kwa Deni",
    selectDeniCustomer: "Chagua Mteja wa Deni",
    clearCart: "Futa",
    totalPayable: "Jumla ya Kulipa",
    kraShareNote: "Akiba ya Kodi ya KRA (1.5% TOT)",
    merkleChainTitle: "Mnyororo wa Merkle wa Risiti za Ndani",
    merkleChainValid: "SHA-256 Imethibitishwa",
    merkleHeadLabel: "Kichwa cha Merkle",
    receiptConfirmed: "Imehifadhiwa Kwenye Daftari la Ndani",
    deniLedgerTitle: "Daftari la Deni la Wateja",
    addCustomerDeniTitle: "Sajili Mteja kwa Hiari (Bila Kusoma Majina ya Simu)",
    customerName: "Jina la Mteja",
    customerPhone: "Namba ya Simu (+2547...)",
    dueDate: "Tarehe ya Kulipa",
    addTabCustomer: "Fungua Daftari la Deni",
    sendSmsReminder: "Tuma Ujumbe wa SMS",
    smsQueuedNotice: "Ukumbusho wa SMS umewekwa kwenye foleni ya Africa's Talking",
    recordRepayment: "Pokea KES 50",
    kraVaultTitle: "KRA eTIMS & Akiba ya 1.5% Turnover Tax",
    kraRateNotice: "Inahesabiwa kwa senti kamili za KES kwa kiwango cha 1.50% ya mauzo.",
    kraGrossSales: "Jumla ya Mauzo",
    kraTaxAccrued: "Kodi ya 1.5% TOT",
    kraEtimsSynced: "Hali ya Foleni ya eTIMS",
    restockTitle: "Agiza Stoo • Rasimu ya Mzigo wa B2B",
    restockSubtitle: "Imetayarishwa na mfumo wa utabiri wa kuisha stoo ndani ya saa 48-72",
    approveRestockCart: "Idhinisha Agizo la Stoo (B2B)",
    restockApproved: "Agizo la Stoo Limeidhinishwa na Kuwekwa Foleni",
    stockoutRisk48h: "Hatari ya Kuisha (Saa 48)",
    safetyStock: "Akiba ya Usalama",
    recommendedPacks: "Mifuko/Kreti",
    cakIsolationNote: "Sheria ya CAK Kifungu 21(4): Una uhuru kamili wa kupanga bei yako bila kuonyeshwa bei za maduka mengine.",
  },
};
