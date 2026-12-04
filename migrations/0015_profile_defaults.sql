CREATE TRIGGER user_init_names AFTER INSERT ON users WHEN new.first_name='' BEGIN
    UPDATE users SET first_name=CASE WHEN instr(name,' ')=0 THEN name ELSE substr(name,1,instr(name,' ')-1) END,
      last_name=CASE WHEN instr(name,' ')=0 THEN '' ELSE substr(name,instr(name,' ')+1) END
    WHERE id=new.id;
END;
