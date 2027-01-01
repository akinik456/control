'use strict';

const {onRequest} = require('firebase-functions/v2/https');
const {initializeApp} = require('firebase-admin/app');
const {getAuth} = require('firebase-admin/auth');
const {getFirestore, Timestamp, FieldValue} = require('firebase-admin/firestore');
const {getDatabaseWithUrl} = require('firebase-admin/database');
const {randomInt, randomBytes, createHash, createHmac} = require('node:crypto');
const {verifyWifiLicense} = require('./license');
const {verifyProductionRegistration} = require('./production_registration');
const {onDocumentUpdated} = require('firebase-functions/v2/firestore');
initializeApp();

const db = getFirestore();

const rtdb = getDatabaseWithUrl(
  'https://lynracontrol-default-rtdb.europe-west1.firebasedatabase.app'
);
const options = {region:'europe-west1', maxInstances:2, concurrency:10, timeoutSeconds:30, cors:['https://lynra.app']};
const hash = s => createHash('sha256').update(s).digest('hex');
const codes = db.collection('readRequests');
// Format 4 uses the Direct44 hardware profile: I1..4, Q1..4 and M1..32.
// Check address domains before accepting/transferring a v4 program.
// Full execution/RTC/timer validation remains in the existing engine.
function validIqMAddresses(program) {
  if (program.formatVersion !== 4 && program.formatVersion !== 5) return true;
  const analogVersion = program.formatVersion === 5;
  const bounds = 1000000000000000;
  const micro = n => Number.isSafeInteger(n) && Math.abs(n) <= bounds;
  const unitOK = u => typeof u === 'string' && u.length <= 16 && !u.includes('\u0000') &&
    [...u].every(ch => { const c=ch.codePointAt(0); return c<0xD800 || c>0xDFFF; });
  let config = null;
  if (program.analogInputs != null) {
    if (!analogVersion || !Array.isArray(program.analogInputs) || program.analogInputs.length !== 1) return false;
    config = program.analogInputs[0];
    if (!config || config.channel !== 1 || !['voltage','current'].includes(config.type) ||
        !micro(config.engineeringMin) || !micro(config.engineeringMax) ||
        config.engineeringMin === config.engineeringMax || !unitOK(config.unit) ||
        !Number.isInteger(config.decimals) || config.decimals < 0 || config.decimals > 6) return false;
  }
  if (analogVersion && !config) return false;
  const analogOK = c => {
    if (!analogVersion || !config || c.trigger !== 'highLevel' || c.expectedState !== true ||
        (c.negated != null && c.negated !== false) || c.rtc != null) return false;
    const a = c.analog;
    if (!a || a.channel !== 1 || a.unit !== config.unit ||
        !micro(a.low) || !micro(a.high) || !micro(a.hysteresis) || a.hysteresis < 0) return false;
    const h=a.hysteresis, lo=a.low, hi=a.high;
    if (['ge','gt','le','lt'].includes(a.op)) return hi===0 && micro(lo-h) && micro(lo+h);
    if (a.op==='between') return hi>lo && micro(lo-h) && micro(hi+h);
    if (a.op==='outside') return hi>lo && h<=Math.floor((hi-lo)/2);
    return false;
  };
  const marker = n => Number.isInteger(n) && n >= 97 && n <= 128;
  const physical = n => Number.isInteger(n) && n >= 1 && n <= 4;
  const source = n => physical(n) || marker(n) ||
    (Number.isInteger(n) && n >= 65 && n <= 68);
  const target = n => physical(n) || marker(n);
  const object = x => x !== null && typeof x === 'object' && !Array.isArray(x);
  const condition = c => object(c) &&
    (c.inputIndex === 35 ? analogOK(c) :
      (c.analog == null && (source(c.inputIndex) || c.inputIndex === 33 ||
        (c.inputIndex === 34 && object(c.rtc)))));
  const action = a => {
    if (!object(a) || typeof a.type !== 'string') return false;
    if (a.type !== 'delay' && !target(a.outputIndex)) return false;
    // Absent/null optional parameters use the firmware's existing defaults.
    const check = (key, optional) => a[key] == null ||
      (optional && a[key] === 0) || source(a[key]);
    const resetUsed = ['onOffDelay', 'onDelay', 'offDelay', 'upDownCounter',
      'hoursCounter', 'stopwatchTimer'].includes(a.type) ||
      (a.type === 'edgeWipingRelay' && a.timerRepeat === true);
    if (resetUsed && !check('resetInputIndex', true)) return false;
    if (a.type === 'upDownCounter' &&
        (!check('counterInputIndex', false) || !check('directionInputIndex', true))) return false;
    if (a.type === 'hoursCounter' &&
        (!check('hoursEnableInputIndex', false) || !check('hoursResetAllInputIndex', true))) return false;
    if (a.type === 'thresholdTrigger' && !check('thresholdInputIndex', false)) return false;
    return true;
  };
  const ruleAnalogOK = g => {
    if (!analogVersion) return true;
    const direct = g.conditions || [], groups = g.conditionGroups || [];
    const conditions = direct.concat(...groups.map(s => s.conditions));
    const hasAnalog = conditions.some(c => c.inputIndex === 35);
    if (!hasAnalog) return true;
    return !(direct.length && groups.length) && !g.actions.some(a =>
      a.virtualStart === true || ['upDownCounter','hoursCounter','thresholdTrigger'].includes(a.type));
  };
  if (!Array.isArray(program.controlBlocks) || !program.controlBlocks.length) return false;
  return program.controlBlocks.every(b => object(b) && Array.isArray(b.groups) &&
    b.groups.every(g => object(g) &&
      (g.conditions == null || (Array.isArray(g.conditions) && g.conditions.every(condition))) &&
      (g.conditionGroups == null || (Array.isArray(g.conditionGroups) &&
        g.conditionGroups.every(s => object(s) && Array.isArray(s.conditions) &&
          s.conditions.length > 0 && s.conditions.every(condition)))) &&
      Array.isArray(g.actions) && g.actions.every(action) && ruleAnalogOK(g)));
}

class Failure extends Error { constructor(status,message){super(message);this.status=status;} }
function endpoint(fn){return onRequest(options,async(req,res)=>{
  res.set('Cache-Control','no-store');
  if(req.method!=='POST') return res.status(405).json({error:'POST required'});
  if(!req.is('application/json')) return res.status(415).json({error:'JSON required'});
  if(!req.body || typeof req.body!=='object' || Buffer.byteLength(JSON.stringify(req.body))>200000) return res.status(400).json({error:'Invalid body'});
  try {res.json(await fn(req));} catch(e){if(!e.status) console.error('Backend error',e.code || e.name);res.status(e.status||500).json({error:e.status?e.message:'Server error'});}
});}
async function uid(req){const m=/^Bearer (\S+)$/.exec(req.get('Authorization')||'');if(!m)throw new Failure(401,'Authentication required');try{return (await getAuth().verifyIdToken(m[1])).uid;}catch{throw new Failure(401,'Invalid authentication');}}
async function limit(key,max,windowMs){const ref=db.collection('readRateLimits').doc(hash(key));await db.runTransaction(async t=>{const s=await t.get(ref);const d=s.data();const now=Date.now();const active=d && d.expiresAt.toMillis()>now;const count=active?d.count:0;if(count>=max)throw new Failure(429,'Too many requests');t.set(ref,{count:count+1,expiresAt:active?d.expiresAt:Timestamp.fromMillis(now+windowMs)});});}
function codeOf(req){const c=req.body.code;if(typeof c!=='string'||!/^\d{6}$/.test(c))throw new Failure(400,'Invalid code');return c;}
function active(d){return d && !d.used && d.expiresAt.toMillis()>Date.now();}
exports.createReadRequest=endpoint(async req=>{
 const owner=await uid(req);await limit('create:'+owner,5,30*60000);
 for(let i=0;i<12;i++){
  const code=String(randomInt(100000,1000000));const ref=codes.doc(code);const requestId=randomBytes(16).toString('hex');
  const expiresAt=Timestamp.fromMillis(Date.now()+30*60000);
  const ok=await db.runTransaction(async t=>{const s=await t.get(ref);if(s.exists&&s.data().expiresAt.toMillis()>Date.now())return false;t.set(ref,{ownerId:owner,requestId,expiresAt,used:false,createdAt:FieldValue.serverTimestamp()});return true;});
  if(ok)return {code,requestId,expiresAt:expiresAt.toMillis()};
 }throw new Failure(503,'Try again');
});
exports.validateReadCode=endpoint(async req=>{
 await limit('validate:'+req.ip,10,15*60000);const code=codeOf(req);const ref=codes.doc(code);const token=randomBytes(32).toString('hex');
 await db.runTransaction(async t=>{const s=await t.get(ref);const d=s.data();if(!active(d))throw new Failure(404,'Code invalid or expired');t.update(ref,{tokenHash:hash(token)});});return {token};
});
exports.submitReadProgram=endpoint(async req=>{
 await limit('submit:'+req.ip,10,15*60000);const code=codeOf(req);const {token,programJson}=req.body;
 if(typeof token!=='string'||! /^[a-f0-9]{64}$/.test(token)||typeof programJson!=='string'||Buffer.byteLength(programJson)>32768)throw new Failure(400,'Invalid program or token');
 let p;try{p=JSON.parse(programJson);}catch{throw new Failure(400,'Invalid JSON');}
 if(!p||![2, 3, 4, 5].includes(p.formatVersion)||!validIqMAddresses(p)||typeof p.name!=='string'||p.name.length>256||!Array.isArray(p.controlBlocks)||!p.controlBlocks.length)throw new Failure(400,'Invalid program format');
 await db.runTransaction(async t=>{const ref=codes.doc(code);const s=await t.get(ref);const d=s.data();if(!active(d)||d.tokenHash!==hash(token))throw new Failure(403,'Code or token invalid');
 const dest=db.collection('users').doc(d.ownerId).collection('programs').doc('read_'+d.requestId);
 t.create(dest,{name:p.name,program:p,createdAt:FieldValue.serverTimestamp(),updatedAt:FieldValue.serverTimestamp()});t.update(ref,{used:true,tokenHash:FieldValue.delete(),completedAt:FieldValue.serverTimestamp()});});return {ok:true};
});
// V2: indefinite, single-use read links. Legacy 6-digit requests retain
// their original expiry and API, and cannot access these documents.
function readLinkCredentials(req) {
  const {requestId, token} = req.body;
  if (typeof requestId !== 'string' || !/^[a-f0-9]{32}$/.test(requestId) ||
      typeof token !== 'string' || !/^[a-f0-9]{64}$/.test(token)) {
    throw new Failure(400, 'Invalid read link');
  }
  return {requestId, token, ref: codes.doc('v2_' + requestId)};
}
function checkReadLink(d, token) {
  if (!d || d.schemaVersion !== 2 || d.tokenHash !== hash(token)) {
    throw new Failure(404, 'Invalid read link');
  }
  return d;
}
exports.createReadLink = endpoint(async req => {
  const ownerId = await uid(req);
  await limit('createLink:' + ownerId, 5, 30*60000);
  const requestId = randomBytes(16).toString('hex');
  const token = randomBytes(32).toString('hex');
  await codes.doc('v2_' + requestId).create({
    schemaVersion: 2, ownerId, requestId, tokenHash: hash(token),
    status: 'pending', createdAt: FieldValue.serverTimestamp()
  });
  return {requestId, token};
});
exports.validateReadLink = endpoint(async req => {
  await limit('validateLink:' + req.ip, 60, 15*60000);
  const {ref, token} = readLinkCredentials(req);
  const d = checkReadLink((await ref.get()).data(), token);
  return {status: d.status};
});
exports.submitReadLink = endpoint(async req => {
  await limit('submitLink:' + req.ip, 20, 15*60000);
  const {ref, token, requestId} = readLinkCredentials(req);
  const {programJson} = req.body;
  if (typeof programJson !== 'string' || !programJson.length ||
      Buffer.byteLength(programJson) > 32768) {
    throw new Failure(400, 'Invalid program size');
  }
  let p;
  try { p = JSON.parse(programJson); }
  catch { throw new Failure(400, 'Invalid JSON'); }
  if (!p || ![2, 3, 4, 5].includes(p.formatVersion) || !validIqMAddresses(p) || typeof p.name !== 'string' ||
      p.name.length > 256 || !Array.isArray(p.controlBlocks) ||
      !p.controlBlocks.length) throw new Failure(400, 'Invalid program format');
  const programHash = hash(programJson);
  await db.runTransaction(async t => {
    const d = checkReadLink((await t.get(ref)).data(), token);
    // Retrying the exact same payload after a lost HTTP response is safe.
    if (d.status === 'completed' && d.programHash === programHash) return;
    if (d.status !== 'pending') throw new Failure(409, 'Read link closed');
    const dest = db.collection('users').doc(d.ownerId)
      .collection('programs').doc('read_' + requestId);
    t.create(dest, {name: p.name, program: p, source: 'remoteRead',
      readRequestId: requestId, createdAt: FieldValue.serverTimestamp(),
      updatedAt: FieldValue.serverTimestamp()});
    t.update(ref, {status: 'completed', programHash,
      completedAt: FieldValue.serverTimestamp()});
  });
  return {ok: true};
});
exports.listReadLinks = endpoint(async req => {
  const ownerId = await uid(req);
  await limit('listLink:' + ownerId, 60, 60000);
  const snapshot = await codes.where('ownerId', '==', ownerId).get();
  const requests = snapshot.docs.map(s => s.data())
    .filter(d => d.schemaVersion === 2 && d.status === 'pending')
    .map(d => ({requestId: d.requestId, createdAt: d.createdAt?.toMillis() || 0}))
    .sort((a,b) => b.createdAt - a.createdAt);
  return {requests};
});
exports.cancelReadLink = endpoint(async req => {
  const ownerId = await uid(req);
  await limit('cancelLink:' + ownerId, 30, 60000);
  const {requestId} = req.body;
  if (typeof requestId !== 'string' || !/^[a-f0-9]{32}$/.test(requestId)) {
    throw new Failure(400, 'Invalid request');
  }
  const ref = codes.doc('v2_' + requestId);
  const status = await db.runTransaction(async t => {
    const d = (await t.get(ref)).data();
    if (!d || d.schemaVersion !== 2 || d.ownerId !== ownerId)
      throw new Failure(404, 'Request not found');
    if (d.status === 'pending') {
      t.update(ref, {status: 'cancelled', cancelledAt: FieldValue.serverTimestamp()});
      return 'cancelled';
    }
    return d.status;
  });
  return {status};
});

exports.registerDevice = endpoint(async req => {
  const authUid = await uid(req);

  const {
    deviceId,
    pairingCode,
    activationCode,
    productionProof,
    model,
    serialNumber,
    hardwareVersion,
    firmwareVersion
  } = req.body;

  if (typeof deviceId !== 'string' ||
      !/^[A-F0-9]{12}$/.test(deviceId)) {
    throw new Failure(400, 'Invalid device ID');
  }

  if (typeof pairingCode !== 'string' ||
      !/^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$/.test(pairingCode)) {
    throw new Failure(400, 'Invalid pairing code');
  }

  const metadata = {
    model,
    serialNumber,
    hardwareVersion,
    firmwareVersion
  };

  for (const value of Object.values(metadata)) {
    if (typeof value !== 'string' ||
        value.length === 0 ||
        value.length > 64) {
      throw new Failure(400, 'Invalid device metadata');
    }
  }

  await limit('registerDevice:' + authUid, 10, 60000);


  const deviceRef = db.collection('devices')
    .doc(deviceId);

  const uidRef = db.collection('deviceByAuthUid')
    .doc(authUid);

  const pairingRef = db.collection('deviceByPairingCode')
    .doc(hash(pairingCode));

  const result = await db.runTransaction(async t => {

    const production = await t.get(db.collection('manufacturedDevices').doc(deviceId));
    if (!production.exists || production.data().status !== 'ACTIVE' ||
        production.data().pairingHash !== hash(pairingCode)) {
      throw new Failure(403, 'Production verification failed');
    }
    // New firmware proves possession of the factory secret. Older firmware
    // may still use its valid legacy signature during the transition.
    // A malformed supplied proof never falls back to the legacy path.
    if (productionProof !== undefined) {
      if (!verifyProductionRegistration(production.data(), deviceId, authUid, productionProof)) {
        throw new Failure(403, 'Production proof invalid');
      }
    } else if (!verifyWifiLicense(deviceId, activationCode)) {
      throw new Failure(403, 'Production proof required');
    }
    const deviceSnap = await t.get(deviceRef);
    const uidSnap = await t.get(uidRef);
    const pairingSnap = await t.get(pairingRef);

    if (deviceSnap.exists &&
        deviceSnap.data().authUid !== authUid) {
      console.warn('[REGISTRY] 409: Device already registered');
        throw new Failure(409, 'Device already registered');
    }

    if (uidSnap.exists &&
        uidSnap.data().deviceId !== deviceId) {
      console.warn('[REGISTRY] 409: UID already registered');
        throw new Failure(409, 'UID already registered');
    }

    if (pairingSnap.exists &&
        pairingSnap.data().deviceId !== deviceId) {
      console.warn('[REGISTRY] 409: Pairing code already registered');
        throw new Failure(409, 'Pairing code already registered');
    }

    if (deviceSnap.exists) {
      if (!uidSnap.exists || !pairingSnap.exists) {
        console.warn('[REGISTRY] 409: Registration mismatch');
        throw new Failure(409, 'Registration mismatch');
      }

      t.update(deviceRef, {
        firmwareVersion,
        wifiLicensed: true
      });

      return {
        ok: true,
        deviceId,
        alreadyRegistered: true
      };
    }

    t.create(deviceRef, {
      authUid,
      model,
      serialNumber,
      hardwareVersion,
      firmwareVersion,
      // Compatibility flag: registered Wi-Fi device, not a paid entitlement.
      wifiLicensed: true,
      registeredAt: FieldValue.serverTimestamp(),
      schemaVersion: 1
    });

    t.set(uidRef, {
      deviceId
    });

    t.set(pairingRef, {
      deviceId
    });

    return {
      ok: true,
      deviceId,
      alreadyRegistered: false
    };
  });
	await rtdb.ref(`deviceOwners/${deviceId}`)
		.transaction(current => {
			if (current === null) {
				return authUid;
			}

			if (current === authUid) {
				return current;
			}

			return undefined;
		})
		.then(transaction => {
			if (!transaction.committed) {
				console.warn('[REGISTRY] 409: RTDB ownership mismatch');
        throw new Failure(409, 'RTDB ownership mismatch');
			}
		});

	await rtdb.ref(`devices/${deviceId}/config`)
		.transaction(current => {
			if (current !== null) {
				return current;
			}

			return {
				monitoringEnabled: false,
				publishIntervalMs: 5000
			};
		});
  return result;
});
async function createDevicePairing(userUid, deviceId, pairingCode, firmwareVersion) {
  const deviceRef = db.collection('devices').doc(deviceId);
  const userDeviceRef = db.collection('users').doc(userUid).collection('devices').doc(deviceId);
  const memberRef = deviceRef.collection('members').doc(userUid);
  const productionRef = db.collection('manufacturedDevices').doc(deviceId);
  const indexRef = db.collection('deviceByPairingCode').doc(hash(pairingCode));
  return db.runTransaction(async t => {
    const [production, deviceSnap, saved, member, index] = await Promise.all([
      t.get(productionRef), t.get(deviceRef), t.get(userDeviceRef), t.get(memberRef), t.get(indexRef)
    ]);
    if (!production.exists || production.data().status !== 'ACTIVE' ||
        production.data().pairingHash !== hash(pairingCode)) {
      throw new Failure(403, 'Production verification failed');
    }
    const identity = productionIdentity(production.data());
    const device = deviceSnap.data();
    if (device?.authUid === userUid) throw new Failure(403, 'Invalid user account');
    const monitor = device?.wifiLicensed === true && index.exists && index.data().deviceId === deviceId;
    const parts = firmwareVersion.split('.').map(Number);
    const firmwareVersionCode = (parts[0]<<16) | (parts[1]<<8) | parts[2];
    const fields = {firmwareVersion, firmwareVersionCode, ...identity, permissions: {monitor}};
    if (saved.exists) t.update(userDeviceRef, fields);
    else t.create(userDeviceRef, {...fields, name: identity.model || device?.model || 'LynraControl', pairedAt: FieldValue.serverTimestamp()});
    if (monitor && member.data()?.monitor !== true) {
      t.set(memberRef, {monitor: true});
      t.update(deviceRef, {pairingRevision: FieldValue.increment(1)});
    } else if (!monitor && member.exists) {
      t.delete(memberRef);
      if (deviceSnap.exists) t.update(deviceRef, {pairingRevision: FieldValue.increment(1)});
    }
    return {alreadyPaired: saved.exists, monitor, sync: monitor || (deviceSnap.exists && member.exists)};
  });
}

async function syncDeviceAccess(deviceId) {

  const deviceRef = db.collection('devices')
    .doc(deviceId);

  const desired = await db.runTransaction(async t => {

    const deviceSnap = await t.get(deviceRef);

    if (!deviceSnap.exists) {
      throw new Failure(404, 'Device not found');
    }

    const membersSnap = await t.get(
      deviceRef.collection('members')
    );

    const access = {};
		
    for (const member of membersSnap.docs) {
      if (member.data().monitor === true) {
        access[member.id] = {
          monitor: true
        };
      }
    }

    return {
      revision: deviceSnap.data().pairingRevision || 0,
      access,
      monitoringEnabled: Object.keys(access).length > 0
    };
  });

  const deviceRtdbRef = rtdb.ref(`devices/${deviceId}`);

	const initial = await deviceRtdbRef.once('value');	

	const result = await deviceRtdbRef.transaction(current => {			 

      if (current === null) {
				return null;
			}

			if (!current.config) {
				return undefined;
			}

      const currentRevision =
        current.pairingRevision || 0;

      if (currentRevision > desired.revision) {
        return undefined;
      }

      current.access = desired.access;

      current.config.monitoringEnabled =
        desired.monitoringEnabled;

      current.pairingRevision = desired.revision;

      return current;
    });		
	
  if (!result.committed ||
    !result.snapshot.child('config').exists()) {

    const current = result.snapshot.val();

    if (!current ||
        !current.config ||
        !(current.pairingRevision > desired.revision)) {
      throw new Failure(503, 'Access sync failed');
    }
  }
}
exports.pairDevice = endpoint(async req => {

  const userUid = await uid(req);

  await limit('pairDevice:' + userUid, 10, 60000);

  const deviceId = productionId(req);
  const {pairingCode, firmwareVersion} = req.body;
  if (typeof pairingCode !== 'string' || !/^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$/.test(pairingCode)) {
    throw new Failure(400, 'Invalid pairing code');
  }
  if (typeof firmwareVersion !== 'string' || !/^(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})$/.test(firmwareVersion) ||
      firmwareVersion.split('.').some(v => Number(v) > 255)) {
    throw new Failure(400, 'Invalid firmware version');
  }
  const result = await createDevicePairing(userUid, deviceId, pairingCode, firmwareVersion);
  if (result.sync) await syncDeviceAccess(deviceId);
  return {ok: true, deviceId, alreadyPaired: result.alreadyPaired, monitor: result.monitor};
});
async function removeDevicePairing(userUid, deviceId) {

  const deviceRef = db.collection('devices')
    .doc(deviceId);

  const userDeviceRef = db.collection('users')
    .doc(userUid)
    .collection('devices')
    .doc(deviceId);

  const memberRef = deviceRef.collection('members')
    .doc(userUid);

  return db.runTransaction(async t => {

    const deviceSnap = await t.get(deviceRef);
    const pairingSnap = await t.get(userDeviceRef);
    const memberSnap = await t.get(memberRef);


    if (!pairingSnap.exists && !memberSnap.exists) {
      return {
        alreadyUnpaired: true, sync: deviceSnap.exists && deviceSnap.data().wifiLicensed === true
      };
    }

    t.delete(userDeviceRef);
    t.delete(memberRef);

    if (deviceSnap.exists && memberSnap.exists) t.update(deviceRef, {
      pairingRevision: FieldValue.increment(1)
    });

    return {
      alreadyUnpaired: false, sync: deviceSnap.exists && deviceSnap.data().wifiLicensed === true
    };
  });
}
exports.unpairDevice = endpoint(async req => {

  const userUid = await uid(req);

  await limit('unpairDevice:' + userUid, 10, 60000);

  const {deviceId} = req.body;

  if (typeof deviceId !== 'string' ||
      !/^[A-F0-9]{12}$/.test(deviceId)) {
    throw new Failure(400, 'Invalid device ID');
  }

  const result = await removeDevicePairing(
    userUid,
    deviceId
  );

  if (result.sync) await syncDeviceAccess(deviceId);

  return {
    ok: true,
    deviceId,
    alreadyUnpaired: result.alreadyUnpaired
  };
});
exports.reconcileDeviceAccess = onDocumentUpdated(
  {
    document: 'devices/{deviceId}',
    region: 'europe-west1',
    retry: true,
    maxInstances: 2
  },
  async event => {

    const before = event.data.before.data();
    const after = event.data.after.data();

    const beforeRevision = before.pairingRevision || 0;
    const afterRevision = after.pairingRevision || 0;

    if (beforeRevision === afterRevision) {
      return;
    }

    await syncDeviceAccess(event.params.deviceId);
  }
);
exports.syncDeviceProgram = endpoint(async req => {

  const authUid = await uid(req);

  const {
    deviceId,
    programId,
    programJson
  } = req.body;

  if (typeof deviceId !== 'string' ||
      !/^[A-F0-9]{12}$/.test(deviceId)) {
    throw new Failure(400, 'Invalid device ID');
  }

  if (typeof programId !== 'string' ||
      !/^[a-f0-9]{64}$/.test(programId)) {
    throw new Failure(400, 'Invalid program ID');
  }

  await limit(
    'syncDeviceProgram:' + authUid,
    20,
    60000
  );

  const deviceRef = db.collection('devices')
    .doc(deviceId);

  const programRef = deviceRef
    .collection('program')
    .doc('current');

  return db.runTransaction(async t => {

    const deviceSnap = await t.get(deviceRef);

    if (!deviceSnap.exists) {
      throw new Failure(404, 'Device not found');
    }

    const device = deviceSnap.data();

    if (device.authUid !== authUid ||
        device.wifiLicensed !== true) {
      throw new Failure(403, 'Access denied');
    }

    const membersSnap = await t.get(
      deviceRef.collection('members')
        .where('monitor', '==', true)
        .limit(1)
    );

    if (membersSnap.empty) {
      throw new Failure(403, 'Monitoring disabled');
    }

    const programSnap = await t.get(programRef);

    if (programSnap.exists &&
        programSnap.data().programId === programId) {

      return {
        ok: true,
        programId,
        uploadRequired: false,
        updated: false
      };
    }

    if (programJson === undefined) {

      return {
        ok: true,
        programId,
        uploadRequired: true,
        updated: false
      };
    }

    if (typeof programJson !== 'string' ||
        Buffer.byteLength(programJson) === 0 ||
        Buffer.byteLength(programJson) > 32768) {
      throw new Failure(400, 'Invalid program size');
    }

    if (hash(programJson) !== programId) {
      throw new Failure(400, 'Program hash mismatch');
    }

    let program;

    try {
      program = JSON.parse(programJson);
    } catch {
      throw new Failure(400, 'Invalid JSON');
    }

    if (!program ||
        ![2, 3, 4, 5].includes(program.formatVersion) ||
        !validIqMAddresses(program) ||
        typeof program.name !== 'string' ||
        !Array.isArray(program.controlBlocks)) {
      throw new Failure(400, 'Invalid program format');
    }

    t.set(programRef, {
      programId,
      programJson,
      updatedAt: FieldValue.serverTimestamp(),
      schemaVersion: 1
    });

    return {
      ok: true,
      programId,
      uploadRequired: false,
      updated: true
    };

  });

});

// Factory inventory only. No client SDK access.
async function factoryUid(req) {
  const m = /^Bearer (\S+)$/.exec(req.get('Authorization') || '');
  if (!m) throw new Failure(401, 'Authentication required');
  let token;
  try { token = await getAuth().verifyIdToken(m[1], true); }
  catch { throw new Failure(401, 'Invalid authentication'); }
  if (token.factoryAdmin !== true) throw new Failure(403, 'Factory access required');
  return token.uid;
}
function productionId(req) {
  const id = req.body.deviceId;
  if (typeof id !== 'string' || !/^[A-F0-9]{12}$/.test(id))
    throw new Failure(400, 'Invalid device ID');
  return id;
}
function productionPairing(id, uniqueCode) {
  const digest = createHmac('sha256', Buffer.from(uniqueCode, 'hex'))
    .update(`LYNRACONTROL|V1|${id}|PAIRING`).digest();
  const alphabet = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
  let code = '';
  for (let i = 0; i < 16; i++) {
    if (i && i % 4 === 0) code += '-';
    let v = 0;
    for (let j = 0; j < 5; j++) {
      const b = i * 5 + j;
      v = (v << 1) | ((digest[b >> 3] >> (7 - b % 8)) & 1);
    }
    code += alphabet[v];
  }
  return code;
}
function productionProfile(raw) {
  if (typeof raw !== 'string' || raw.length > 2048) throw new Failure(400,'Invalid production profile');
  let p; try { p = JSON.parse(raw); } catch { throw new Failure(400,'Invalid production profile'); }
  if (!p || typeof p !== 'object' || Array.isArray(p)) throw new Failure(400,'Invalid production profile');
  for (const [key,max] of [['model',64],['pcbId',32],['pcbRevision',16]]) {
    if (typeof p[key] !== 'string' || p[key].length > max || !/^[A-Za-z0-9_.-]+$/.test(p[key])) throw new Failure(400,'Invalid '+key);
  }
  if (![1,2].includes(p.hardwareProfile) || !Array.isArray(p.capabilities) || p.capabilities.length !== 9 ||
      p.capabilities.some((v,i)=>!Number.isInteger(v)||v<0||v>(i<2?32:i>=6?1:255))) throw new Failure(400,'Invalid hardware profile');
  if (JSON.stringify(p.capabilities)!==JSON.stringify([4,4,0,0,1,1,1,1,0])) throw new Failure(400,'Unsupported capabilities');
  return {model:p.model,pcbId:p.pcbId,pcbRevision:p.pcbRevision,hardwareProfile:p.hardwareProfile,capabilities:p.capabilities};
}
exports.prepareProduction = endpoint(async req => {
  const admin = await factoryUid(req);
  const deviceId = productionId(req);
  await limit('prepareProduction:' + admin, 60, 60000);
  const profile = req.body.profile === undefined ? null : productionProfile(req.body.profile);
  const ref = db.collection('manufacturedDevices').doc(deviceId);
  return db.runTransaction(async t => {
    const snap = await t.get(ref);
    if (snap.exists) {
      const d = snap.data();
      if (d.schemaVersion !== 2 || !d.profile) throw new Failure(409,'Old production record; reset prototype first');
      if (d.status === 'ACTIVE') return {ok:true, deviceId, status:'ACTIVE'};
      if (d.status !== 'PENDING' || !/^[A-F0-9]{32}$/.test(d.uniqueCode))
        throw new Failure(409, 'Invalid production record');
      if (profile && JSON.stringify(profile)!==JSON.stringify(productionProfile(JSON.stringify(d.profile)))) throw new Failure(409,'Pending profile differs');
      return {ok:true, deviceId, status:'PENDING', uniqueCode:d.uniqueCode, profile:d.profile, productionTime:d.productionTime};
    }
    if (!profile) throw new Failure(400,'Production profile required');
    const productionTime = Math.floor(Date.now()/1000);
    const uniqueCode = randomBytes(16).toString('hex').toUpperCase();
    const pairingHash = hash(productionPairing(deviceId, uniqueCode));
    const uniqueRef = db.collection('productionUniqueCodes').doc(hash(uniqueCode));
    const pairRef = db.collection('productionPairingCodes').doc(pairingHash);
    const legacyRef = db.collection('deviceByPairingCode').doc(pairingHash);
    const [u,p,l] = await Promise.all([t.get(uniqueRef),t.get(pairRef),t.get(legacyRef)]);
    if (u.exists || p.exists || l.exists) throw new Failure(409, 'Code collision; retry');
    t.create(uniqueRef,{deviceId});
    t.create(pairRef,{deviceId});
    t.create(ref,{deviceId,uniqueCode,pairingHash,status:'PENDING',schemaVersion:2,profile,productionTime,
      model:profile.model,pcbId:profile.pcbId,pcbRevision:profile.pcbRevision,hardwareProfile:profile.hardwareProfile,capabilities:profile.capabilities,
      target:profile.hardwareProfile===1?'ESP32':'ESP32-S3',
      createdBy:admin,createdAt:FieldValue.serverTimestamp()});
    return {ok:true,deviceId,status:'PENDING',uniqueCode,profile,productionTime};
  });
});
exports.completeProduction = endpoint(async req => {
  const admin = await factoryUid(req);
  const deviceId = productionId(req);
  const pairingCode = req.body.pairingCode;
  if (typeof pairingCode !== 'string' || !/^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$/.test(pairingCode))
    throw new Failure(400,'Invalid pairing code');
  await limit('completeProduction:' + admin,60,60000);
  const ref = db.collection('manufacturedDevices').doc(deviceId);
  return db.runTransaction(async t => {
    const snap = await t.get(ref);
    if (!snap.exists) throw new Failure(404,'Production record not found');
    const d = snap.data();
    if (d.schemaVersion !== 2 || !d.profile) throw new Failure(409,'Invalid production schema');
    if (d.pairingHash !== hash(pairingCode)) throw new Failure(403,'Pairing mismatch');
    if (d.status === 'ACTIVE') return {ok:true,deviceId,status:'ACTIVE'};
    if (d.status !== 'PENDING') throw new Failure(409,'Invalid production status');
    t.update(ref,{status:'ACTIVE',activatedBy:admin,activatedAt:FieldValue.serverTimestamp()});
    return {ok:true,deviceId,status:'ACTIVE'};
  });
});

// Dedicated authenticated firmware publishing endpoint. Existing JSON limits unchanged.
const {getStorage} = require('firebase-admin/storage');
const {createPublicKey, verify} = require('node:crypto');
const firmwareKey = createPublicKey({format:'jwk', key:{kty:'EC',crv:'P-256',
  x:Buffer.from('9c83621bdb5bb1d7ce97233d4c0028d3054cc065163f3bc058d6159eb00bbc17','hex').toString('base64url'),
  y:Buffer.from('c1f5f0bd5c029d246da3435b9e3f1b887307c6d2046725d69eb510424104690f','hex').toString('base64url')}});
exports.publishFirmware = onRequest({...options, timeoutSeconds:120, memory:'512MiB', concurrency:1}, async(req,res)=>{
  res.set('Cache-Control','no-store');
  try {
    if(req.method!=='POST') throw new Failure(405,'POST required');
    const admin=await factoryUid(req);
    await limit('publishFirmware:'+admin,10,60000);
    if(!req.is('application/json')) throw new Failure(415,'JSON required');
    const {image,manifest}=req.body||{};
    const decode=(s,max)=>{
      if(typeof s!=='string'||s.length>Math.ceil(max/3)*4) throw new Failure(400,'Invalid payload size');
      const b=Buffer.from(s,'base64');
      if(b.length>max||b.toString('base64')!==s) throw new Failure(400,'Invalid base64');
      return b;
    };
    const bin=decode(image,4194304), m=decode(manifest,170);
    if(m.length!==170||bin.length<24||m.readUInt32LE(0)!==bin.length||bin[0]!==0xe9) throw new Failure(400,'Invalid image or manifest');
    const target=({1:'ESP32',2:'ESP32-S3'})[m[8]];
    if(!target||bin.readUInt16LE(12)!==(m[8]===1?0:9)) throw new Failure(400,'Target mismatch');
    const count=m[9], hardwareProfiles=[];
    if(count<1||count>16) throw new Failure(400,'Invalid profile count');
    for(let i=0;i<16;i++) {
      const id=m.readUInt32LE(10+4*i);
      if(i<count) {if(!id||id<=(hardwareProfiles.at(-1)||0)) throw new Failure(400,'Invalid profile list');hardwareProfiles.push(id);}
      else if(id) throw new Failure(400,'Invalid profile padding');
    }
    const versionCode=m.readUInt32LE(4);
    if(!versionCode||versionCode>0xffffff) throw new Failure(400,'Invalid version');
    const version=[versionCode>>>16,(versionCode>>>8)&255,versionCode&255].join('.');
    const sha256=hash(bin);
    if(sha256!==m.subarray(74,106).toString('hex')) throw new Failure(400,'SHA-256 mismatch');
    if(!verify('sha256',Buffer.concat([Buffer.from('LYNRACONTROL|FW|PROFILE|'),m.subarray(0,106)]),{key:firmwareKey,dsaEncoding:'ieee-p1363'},m.subarray(106))) throw new Failure(403,'Invalid firmware signature');
    const firmwareId=hash(JSON.stringify([target,version]));
    const storagePath=`firmware/profile/${target}/${version}/firmware.bin`;
    const ref=db.collection('firmwareCatalog').doc(firmwareId);
    const manifest64=m.toString('base64');
    const existing=await ref.get();
    if(existing.exists){
      if(existing.data().sha256!==sha256||existing.data().manifest!==manifest64) throw new Failure(409,'Version already published with different content');
      return res.json({ok:true,firmwareId,alreadyPublished:true});
    }
    const file=getStorage().bucket('lynracontrol.firebasestorage.app').file(storagePath);
    // Create only; retries after an interrupted publish must match the original bytes.
    try {await file.save(bin,{resumable:false,preconditionOpts:{ifGenerationMatch:0},metadata:{contentType:'application/octet-stream',metadata:{published:'true',sha256,manifest:manifest64}}});}
    catch(e){if(Number(e.code)!==412) throw e; const [meta]=await file.getMetadata(); const [bytes]=await file.download(); if(hash(bytes)!==sha256||meta.metadata?.manifest!==manifest64||meta.metadata?.published!=='true') throw new Failure(409,'Storage version conflict');}
    await db.runTransaction(async t=>{
      const s=await t.get(ref);
      if(s.exists){if(s.data().sha256!==sha256||s.data().manifest!==manifest64) throw new Failure(409,'Catalog version conflict');return;}
      t.create(ref,{target,hardwareProfiles,version,versionCode,size:bin.length,sha256,signature:m.subarray(106).toString('base64'),manifest:manifest64,storagePath,published:true,publishedAt:FieldValue.serverTimestamp(),publishedBy:admin,schemaVersion:2});
    });
    res.json({ok:true,firmwareId,alreadyPublished:false});
  } catch(e){if(!e.status) console.error('Firmware publish error',e.code||e.name);res.status(e.status||500).json({error:e.status?e.message:'Server error'});}
});

// Production inventory is authoritative for OTA compatibility.
function productionIdentity(p) {
  if (!p || p.status !== 'ACTIVE' || p.schemaVersion !== 2 ||
      !['ESP32','ESP32-S3'].includes(p.target) ||
      !Number.isInteger(p.hardwareProfile) || p.hardwareProfile < 1 || p.hardwareProfile > 0xffffffff ||
      p.profile?.hardwareProfile !== p.hardwareProfile)
    throw new Failure(409,'Invalid production identity');
  return {model:p.model, target:p.target, hardwareProfile:p.hardwareProfile,
    pcbId:p.pcbId, pcbRevision:p.pcbRevision, capabilities:p.capabilities};
}
function versionCodeOf(v) {
  if(typeof v !== 'string' || !/^(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})\.(?:0|[1-9]\d{0,2})$/.test(v) || v.split('.').some(x=>Number(x)>255))
    throw new Failure(400,'Invalid version');
  const [a,b,c]=v.split('.').map(Number); return (a<<16)|(b<<8)|c;
}
function catalogId(target,version) {return hash(JSON.stringify([target,version]));}
function checkFirmware(f,i,version,code) {
  if(!f || f.schemaVersion!==2 || f.published!==true || f.target!==i.target ||
     !Array.isArray(f.hardwareProfiles) || !f.hardwareProfiles.includes(i.hardwareProfile) ||
     f.version!==version || f.versionCode!==code) throw new Failure(409,'Firmware unavailable or incompatible');
}
function checkSaved(d,i,code,strict=false) {
  if(!d || d.target!==i.target || d.hardwareProfile!==i.hardwareProfile ||
     !Number.isInteger(d.firmwareVersionCode) || d.firmwareVersionCode>code ||
     (strict && d.firmwareVersionCode===code)) throw new Failure(409,'Device or version conflict');
}
function checkPairing(p,code) {
  if(typeof code!=='string'||!/^[A-HJ-NP-Z2-9]{4}(-[A-HJ-NP-Z2-9]{4}){3}$/.test(code)||p?.status!=='ACTIVE'||p.pairingHash!==hash(code))
    throw new Failure(403,'Production verification failed');
}
exports.updateDeviceFirmwareVersion=endpoint(async req=>{
  const owner=await uid(req), deviceId=productionId(req), {pairingCode,firmwareVersion}=req.body;
  const code=versionCodeOf(firmwareVersion);
  await limit('updateDeviceFirmwareVersion:'+owner,10,60000);
  const dest=db.collection('users').doc(owner).collection('devices').doc(deviceId);
  return db.runTransaction(async t=>{
    const [saved,prod]=await Promise.all([t.get(dest),t.get(db.collection('manufacturedDevices').doc(deviceId))]);
    const p=prod.data(); checkPairing(p,pairingCode); const i=productionIdentity(p);
    checkSaved(saved.data(),i,code);
    const f=(await t.get(db.collection('firmwareCatalog').doc(catalogId(i.target,firmwareVersion)))).data();
    checkFirmware(f,i,firmwareVersion,code);
    t.update(dest,{firmwareVersion,firmwareVersionCode:code});
    return {ok:true,deviceId,firmwareVersion,firmwareVersionCode:code};
  });
});
const firmwareLinks=db.collection('firmwareUpdateLinks');
function firmwareLinkRef(req) {
  const token=req.body.token;
  if(typeof token!=='string'||!/^[a-f0-9]{64}$/.test(token)) throw new Failure(400,'Invalid link');
  return firmwareLinks.doc(hash(token));
}
function checkLink(l) {
  if(!l||l.schemaVersion!==2||l.expiresAt.toMillis()<=Date.now()) throw new Failure(404,'Link invalid or expired');
}
function checkLinkIdentity(l,i,f) {
  if(l.target!==i.target||l.hardwareProfile!==i.hardwareProfile||l.firmwareId!==catalogId(i.target,l.version)) throw new Failure(409,'Link identity mismatch');
  checkFirmware(f,i,l.version,l.versionCode);
  if(f.sha256!==l.sha256||f.manifest!==l.manifest) throw new Failure(409,'Firmware changed');
}
exports.createFirmwareUpdateLink=endpoint(async req=>{
  const owner=await uid(req),deviceId=productionId(req),version=req.body.firmwareVersion,code=versionCodeOf(version);
  await limit('createFirmwareUpdateLink:'+owner,10,60000);
  const token=randomBytes(32).toString('hex'),expiresAt=Timestamp.fromMillis(Date.now()+24*3600000);
  await db.runTransaction(async t=>{
    const [saved,prod]=await Promise.all([t.get(db.collection('users').doc(owner).collection('devices').doc(deviceId)),t.get(db.collection('manufacturedDevices').doc(deviceId))]);
    const i=productionIdentity(prod.data()); checkSaved(saved.data(),i,code,true);
    const firmwareId=catalogId(i.target,version),f=(await t.get(db.collection('firmwareCatalog').doc(firmwareId))).data();
    checkFirmware(f,i,version,code);
    t.create(firmwareLinks.doc(hash(token)),{schemaVersion:2,owner,deviceId,firmwareId,target:i.target,hardwareProfile:i.hardwareProfile,version,versionCode:code,sha256:f.sha256,manifest:f.manifest,expiresAt,used:false,createdAt:FieldValue.serverTimestamp()});
  });
  return {ok:true,token,expiresAt:expiresAt.toMillis()};
});
exports.validateFirmwareUpdateLink=endpoint(async req=>{
  const ref=firmwareLinkRef(req); await limit('validateFirmwareUpdateLink:'+req.ip,30,60000);
  return db.runTransaction(async t=>{
    const l=(await t.get(ref)).data(); checkLink(l);
    if(l.used) throw new Failure(409,'Link already completed');
    const [saved,prod,fw]=await Promise.all([t.get(db.collection('users').doc(l.owner).collection('devices').doc(l.deviceId)),t.get(db.collection('manufacturedDevices').doc(l.deviceId)),t.get(db.collection('firmwareCatalog').doc(l.firmwareId))]);
    const i=productionIdentity(prod.data()),f=fw.data(); checkSaved(saved.data(),i,l.versionCode); checkLinkIdentity(l,i,f);
    return {ok:true,deviceId:l.deviceId,hardwareProfile:i.hardwareProfile,expiresAt:l.expiresAt.toMillis(),firmware:{target:f.target,hardwareProfiles:f.hardwareProfiles,version:f.version,versionCode:f.versionCode,size:f.size,sha256:f.sha256,signature:f.signature,manifest:f.manifest,storagePath:f.storagePath,published:true,schemaVersion:2}};
  });
});
exports.completeFirmwareUpdateLink=endpoint(async req=>{
  const ref=firmwareLinkRef(req),deviceId=productionId(req),{pairingCode,firmwareVersion}=req.body;
  await limit('completeFirmwareUpdateLink:'+req.ip,20,60000);
  return db.runTransaction(async t=>{
    const l=(await t.get(ref)).data(); checkLink(l);
    if(l.deviceId!==deviceId||l.version!==firmwareVersion) throw new Failure(409,'Link identity mismatch');
    const dest=db.collection('users').doc(l.owner).collection('devices').doc(deviceId);
    const [saved,prod,fw]=await Promise.all([t.get(dest),t.get(db.collection('manufacturedDevices').doc(deviceId)),t.get(db.collection('firmwareCatalog').doc(l.firmwareId))]);
    const p=prod.data(); checkPairing(p,pairingCode); const i=productionIdentity(p); checkLinkIdentity(l,i,fw.data());
    if(!l.used){checkSaved(saved.data(),i,l.versionCode);t.update(dest,{firmwareVersion:l.version,firmwareVersionCode:l.versionCode});t.update(ref,{used:true,completedAt:FieldValue.serverTimestamp()});}
    return {ok:true,deviceId,firmwareVersion:l.version,firmwareVersionCode:l.versionCode,alreadyCompleted:l.used===true};
  });
});

// LynraControl AI: only this endpoint receives the OpenAI secret.
const {defineSecret} = require('firebase-functions/params');
const {createAiHandler} = require('./ai_program');
const lynraOpenAiKey = defineSecret('LYNRA_OPENAI_API_KEY');
exports.generateAiProgram = onRequest({
  ...options, timeoutSeconds:240, memory:'256MiB', concurrency:4,
  secrets:[lynraOpenAiKey]
}, createAiHandler({
  db,
  verifyToken: token => getAuth().verifyIdToken(token, true),
  getApiKey: () => lynraOpenAiKey.value(),
}));
