'use strict';

const {createHmac, timingSafeEqual} = require('node:crypto');

// Factory inventory is private. Never return or log the unique code or proof.
function verifyProductionRegistration(production, deviceId, authUid, proof) {
  if (!production || production.status !== 'ACTIVE' ||
      production.schemaVersion !== 2 || production.deviceId !== deviceId ||
      typeof production.uniqueCode !== 'string' ||
      production.uniqueCode.length !== 32 || !/^[A-F0-9]{32}$/.test(production.uniqueCode) ||
      typeof deviceId !== 'string' || deviceId.length !== 12 || !/^[A-F0-9]{12}$/.test(deviceId) ||
      typeof authUid !== 'string' || authUid.length === 0 ||
      Buffer.byteLength(authUid, 'utf8') > 128 ||
      typeof proof !== 'string' || proof.length !== 64 || !/^[a-f0-9]{64}$/.test(proof)) {
    return false;
  }
  const expected = createHmac('sha256', Buffer.from(production.uniqueCode, 'hex'))
    .update(`LYNRACONTROL|V1|${deviceId}|REGISTER|${authUid}`, 'utf8')
    .digest();
  return timingSafeEqual(expected, Buffer.from(proof, 'hex'));
}

module.exports = {verifyProductionRegistration};
